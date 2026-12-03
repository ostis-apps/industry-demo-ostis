#include "reporting.hpp"
#include "graph.hpp"

#include <charconv>
#include <cmath>
#include <map>
#include <mutex>

namespace monitoring
{
namespace
{
using Event = ScEventAfterGenerateOutgoingArc<ScType::ConstPermPosArc>;
ScKeynode const resolved{"mon_resolved_incident", ScType::ConstNodeClass};
ScKeynode const escalated{"mon_incident_for_personnel", ScType::ConstNodeClass};
ScKeynode const reports{"mon_incident_report", ScType::ConstNodeClass};
ScKeynode const makeReport{"action_mon_incident_report", ScType::ConstNodeClass};
ScKeynode const updateStats{"action_mon_statistics_update", ScType::ConstNodeClass};
ScKeynode const showReport{"action_mon_show_incident_report", ScType::ConstNodeClass};
ScKeynode const showStats{"action_mon_show_failure_statistics", ScType::ConstNodeClass};
// Event callbacks and UI requests may concern the same incident at the same time.
std::mutex reportingMutex;

bool contains(Graph const & g, ScAddr set, ScAddr item)
{
  return item.IsValid() && g.ctx.CheckConnector(set, item, ScType::ConstPermPosArc);
}

ScAddrSet sources(Graph const & g, ScAddr value, char const * role)
{
  ScAddrSet items;
  auto it =
      g.ctx.CreateIterator5(ScType::ConstNode, ScType::ConstPermPosArc, value, ScType::ConstPermPosArc, g.key(role));
  while (it->Next())
    items.insert(it->Get(0));
  return items;
}

ScAddr reportOf(Graph const & g, ScAddr incident)
{
  for (auto item : sources(g, incident, "rrel_mon_incident"))
    if (contains(g, reports, item))
      return item;
  return {};
}

// nrel_basic_sequence connects membership arcs, so even repeated actions retain their positions.
void appendStep(Graph const & g, ScStructure & view, ScAddr protocol, ScAddr & previous, ScAddr step)
{
  auto member = g.ctx.GenerateConnector(ScType::ConstPermPosArc, protocol, step);
  view << protocol << member << step;
  if (previous.IsValid())
  {
    auto next = g.ctx.GenerateConnector(ScType::ConstCommonArc, previous, member);
    auto label = g.ctx.GenerateConnector(ScType::ConstPermPosArc, ScKeynodes::nrel_basic_sequence, next);
    view << next << label << ScKeynodes::nrel_basic_sequence;
  }
  else
  {
    auto first = g.ctx.GenerateConnector(ScType::ConstPermPosArc, ScKeynodes::rrel_1, member);
    view << first << ScKeynodes::rrel_1;
  }
  previous = member;
}

ScAddr reportGraph(Graph const & g, ScAddr incident)
{
  auto existing = reportOf(g, incident);
  if (existing.IsValid())
    return g.one(existing, "rrel_mon_report_graph");
  bool done = contains(g, resolved, incident), handedOff = contains(g, escalated, incident);
  if (done == handedOff)
    return {};

  // Execution records belong to this incident. Each records an applied option and its time in minutes.
  std::map<double, ScAddr> executions;
  for (auto step : g.all(incident, "rrel_mon_execution"))
  {
    auto time = g.value(step, "rrel_mon_time");
    if (!time || !g.one(step, "rrel_mon_applied_solution").IsValid() || !executions.emplace(*time, step).second)
      return {};
  }
  auto report = g.ctx.GenerateStructure();
  auto view = g.ctx.GenerateStructure();
  auto protocol = g.ctx.GenerateStructure();
  auto outcome = g.key(done ? "mon_outcome_resolved" : "mon_outcome_personnel");
  g.field(view, report, "rrel_mon_incident", incident);
  g.field(view, report, "rrel_mon_chronology", protocol);
  g.field(view, report, "rrel_mon_outcome", outcome);
  ScAddr previous;
  auto signs = g.all(incident, "rrel_mon_sign");
  if (signs.empty())
    signs = g.all(incident, "rrel_mon_source_observation");
  // Signs describe the same initial observation; keep them together without imposing an order.
  if (!signs.empty())
  {
    auto observation = g.ctx.GenerateStructure();
    for (auto sign : signs)
      g.field(view, observation, "rrel_mon_sign", sign);
    appendStep(g, view, protocol, previous, observation);
  }
  auto cause = g.one(incident, "rrel_mon_incident_cause");
  if (!cause.IsValid())
    cause = g.one(incident, "rrel_mon_likely_cause");
  if (!cause.IsValid())
    cause = g.key("mon_unknown");
  g.field(view, report, "rrel_mon_incident_cause", cause);
  appendStep(g, view, protocol, previous, cause);
  ScAddrSet options;
  for (auto const & [time, step] : executions)
  {
    auto option = g.one(step, "rrel_mon_applied_solution");
    if (options.insert(option).second)
      g.field(view, report, "rrel_mon_applied_solution", option);
    appendStep(g, view, protocol, previous, step);
    for (auto role : {"rrel_mon_applied_solution", "rrel_mon_time"})
    {
      auto fields =
          g.ctx.CreateIterator5(step, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, g.key(role));
      while (fields->Next())
        for (size_t i = 0; i < 5; ++i)
          view << fields->Get(i);
    }
  }
  appendStep(g, view, protocol, previous, outcome);
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, report, view);
  g.ctx.GenerateConnector(ScType::ConstPermPosArc, g.key("rrel_mon_report_graph"), arc);
  // Publish last so that C2 can always read a complete report.
  g.member(view, reports, report);
  return view;
}

ScAddr faultClass(Graph const & g, ScAddr incident)
{
  auto classes = g.ctx.CreateIterator3(ScType::ConstNodeClass, ScType::ConstPermPosArc, incident);
  ScAddrSet matches;
  while (classes->Next())
  {
    auto cls = classes->Get(0);
    auto sub = g.ctx.CreateIterator5(
        g.key("emergency"), ScType::ConstCommonArc, cls, ScType::ConstPermPosArc, ScKeynodes::nrel_inclusion);
    if (sub->Next())
      matches.insert(cls);
  }
  return matches.size() == 1 ? *matches.begin() : ScAddr::Empty;
}

// Reports in memory are the source of truth. Re-delivery and repeated clicks cannot increase a total.
ScAddr statisticsGraph(Graph const & g, ScAddr report)
{
  if (!contains(g, reports, report))
    return {};
  auto incident = g.one(report, "rrel_mon_incident");
  if (!incident.IsValid())
    return {};
  auto device = g.one(incident, "rrel_mon_location");
  auto cls = faultClass(g, incident);
  if (!device.IsValid() || !cls.IsValid())
    return {};

  size_t count = 0;
  Number total = 0.;
  for (auto item : sources(g, device, "rrel_mon_location"))
  {
    if (faultClass(g, item) != cls || !reportOf(g, item).IsValid())
      continue;
    ++count;
    auto start = g.value(item, "rrel_mon_incident_start"), end = g.value(item, "rrel_mon_incident_end");
    if (!start || !end || *end < *start)
      total.reset();
    else if (total)
      *total += *end - *start;
  }
  std::string duration = "не определено";
  if (total && std::isfinite(*total))
  {
    char buffer[64];
    auto end = std::to_chars(buffer, buffer + sizeof(buffer), *total, std::chars_format::general, 12);
    duration.assign(buffer, end.ptr);
    if (std::trunc(*total) != *total)
      duration += " минуты";
    else
    {
      int lastTwo = static_cast<int>(std::fmod(*total, 100));
      int last = lastTwo % 10;
      if (lastTwo >= 11 && lastTwo <= 14)
        duration += " минут";
      else if (last == 1)
        duration += " минута";
      else if (last >= 2 && last <= 4)
        duration += " минуты";
      else
        duration += " минут";
    }
  }
  for (auto record : g.all(device, "rrel_mon_failure_statistics"))
  {
    if (g.one(record, "rrel_mon_fault_class") != cls)
      continue;
    auto countLink = g.one(record, "rrel_mon_case_count"), durationLink = g.one(record, "rrel_mon_total_duration");
    auto view = g.one(record, "rrel_mon_report_graph");
    if (!countLink.IsValid() || !durationLink.IsValid() || !view.IsValid())
      return {};
    g.ctx.SetLinkContent(durationLink, duration);
    g.ctx.SetLinkContent(countLink, std::to_string(count));
    return view;
  }
  auto record = g.ctx.GenerateNode(ScType::ConstNode);
  auto view = g.ctx.GenerateStructure();
  auto countValue = g.ctx.GenerateLink(), durationLink = g.ctx.GenerateLink();
  g.ctx.SetLinkContent(countValue, std::to_string(count));
  g.ctx.SetLinkContent(durationLink, duration);
  g.field(view, record, "rrel_mon_fault_class", cls);
  g.field(view, record, "rrel_mon_case_count", countValue);
  g.field(view, record, "rrel_mon_total_duration", durationLink);
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, record, view);
  g.ctx.GenerateConnector(ScType::ConstPermPosArc, g.key("rrel_mon_report_graph"), arc);
  g.field(view, device, "rrel_mon_failure_statistics", record);
  return view;
}

ScResult finish(Graph const & g, ScAction & action, ScAddr view)
{
  if (view.IsValid())
  {
    action.SetResult(view);
    return action.FinishSuccessfully();
  }
  auto failure = g.ctx.GenerateStructure();
  g.field(failure, action, "rrel_mon_failure_reason", g.key("mon_insufficient"));
  action.SetResult(failure);
  return action.FinishUnsuccessfully();
}

class IncidentReportAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return makeReport;
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(reportingMutex);
    Graph g(m_context);
    return finish(g, action, reportGraph(g, event.GetOtherElement()));
  }
};

class StatisticsUpdateAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return updateStats;
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(reportingMutex);
    Graph g(m_context);
    return finish(g, action, statisticsGraph(g, event.GetOtherElement()));
  }
};

template <bool Statistics>
class ReportingCommand : public ScActionInitiatedAgent
{
public:
  ScAddr GetActionClass() const override
  {
    return Statistics ? showStats : showReport;
  }

  ScResult DoProgram(ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(reportingMutex);
    Graph g(m_context);
    auto input = action.GetArgument(1);
    ScAddr view;
    if (input.IsValid())
    {
      if constexpr (Statistics)
        view = statisticsGraph(g, contains(g, reports, input) ? input : reportOf(g, input));
      else
        view = reportGraph(g, input);
    }
    return finish(g, action, view);
  }
};

class ShowIncidentReportCommand : public ReportingCommand<false>
{
};

class ShowFailureStatisticsCommand : public ReportingCommand<true>
{
};
}  // namespace

void registerReportingAgents(ScModule & module)
{
  // Loading an existing sc-memory does not replay the arcs that were present when it was saved.
  ScAgentContext context;
  Graph g(context);
  if (context.SearchElementBySystemIdentifier("rrel_mon_incident").IsValid())
  {
    for (ScAddr terminal : {ScAddr(resolved), ScAddr(escalated)})
    {
      auto incidents = context.CreateIterator3(terminal, ScType::ConstPermPosArc, ScType::ConstNode);
      while (incidents->Next())
        reportGraph(g, incidents->Get(2));
    }
    std::set<std::pair<ScAddr::HashType, ScAddr::HashType>> refreshed;
    auto published = context.CreateIterator3(reports, ScType::ConstPermPosArc, ScType::ConstNode);
    while (published->Next())
    {
      auto report = published->Get(2);
      auto incident = g.one(report, "rrel_mon_incident");
      auto device = g.one(incident, "rrel_mon_location");
      if (device.IsValid() && refreshed.emplace(device.Hash(), faultClass(g, incident).Hash()).second)
        statisticsGraph(g, report);
    }
  }
  module.Agent<IncidentReportAgent>(resolved, escalated)
      ->Agent<StatisticsUpdateAgent>(reports)
      ->Agent<ShowIncidentReportCommand>()
      ->Agent<ShowFailureStatisticsCommand>();
}
}  // namespace monitoring
