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

// The first entry is marked rrel_1. Each next link connects two membership arcs.
void writeChronology(Graph const & g, ScStructure & result, ScAddr protocol, ScAddrVector const & entries)
{
  ScAddr previous;
  for (auto entry : entries)
  {
    auto member = g.ctx.GenerateConnector(ScType::ConstPermPosArc, protocol, entry);
    result << protocol << member << entry;
    if (previous.IsValid())
    {
      auto next = g.ctx.GenerateConnector(ScType::ConstCommonArc, previous, member);
      g.member(result, ScKeynodes::nrel_basic_sequence, next);
    }
    else
      g.member(result, ScKeynodes::rrel_1, member);
    previous = member;
  }
}

// Include the original labelled arcs so an execution can be inspected in sc-web.
void includeExecutionFields(Graph const & g, ScStructure & result, ScAddr step)
{
  for (auto role : {"rrel_mon_time", "rrel_mon_applied_solution"})
  {
    auto fields =
        g.ctx.CreateIterator5(step, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, g.key(role));
    while (fields->Next())
      for (auto element : fields->Get())
        result << element;
  }
}

ScAddr reportGraph(Graph const & g, ScAddr incident)
{
  if (!incident.IsValid())
    return {};
  auto existing = reportOf(g, incident);
  if (existing.IsValid())
    return g.one(existing, "rrel_mon_report_graph");

  bool done = contains(g, resolved, incident);
  if (done == contains(g, escalated, incident))
    return {};

  std::map<double, ScAddr> stepsByTime;
  ScAddrSet solutions;
  for (auto step : g.all(incident, "rrel_mon_execution"))
  {
    auto time = g.value(step, "rrel_mon_time");
    auto solution = g.one(step, "rrel_mon_applied_solution");
    if (!solution.IsValid() || !time || !stepsByTime.emplace(*time, step).second)
      return {};
    solutions.insert(solution);
  }

  auto cause = g.one(incident, "rrel_mon_incident_cause");
  if (!cause.IsValid())
    cause = g.one(incident, "rrel_mon_likely_cause");
  if (!cause.IsValid())
    cause = g.key("mon_unknown");
  auto outcome = g.key(done ? "mon_outcome_resolved" : "mon_outcome_personnel");

  auto report = g.ctx.GenerateStructure();
  auto result = g.ctx.GenerateStructure();
  auto protocol = g.ctx.GenerateStructure();
  g.field(result, report, "rrel_mon_incident", incident);
  g.field(result, report, "rrel_mon_incident_cause", cause);
  g.field(result, report, "rrel_mon_chronology", protocol);
  g.field(result, report, "rrel_mon_outcome", outcome);
  for (auto solution : solutions)
    g.field(result, report, "rrel_mon_applied_solution", solution);

  ScAddrVector entries;
  auto signs = g.all(incident, "rrel_mon_sign");
  if (signs.empty())
    signs = g.all(incident, "rrel_mon_source_observation");
  if (!signs.empty())
  {
    auto observation = g.ctx.GenerateStructure();
    for (auto sign : signs)
      g.field(result, observation, "rrel_mon_sign", sign);
    entries.push_back(observation);
  }
  entries.push_back(cause);
  for (auto const & [time, step] : stepsByTime)
  {
    entries.push_back(step);
    includeExecutionFields(g, result, step);
  }
  entries.push_back(outcome);
  writeChronology(g, result, protocol, entries);

  report.Append(result, g.key("rrel_mon_report_graph"));
  g.member(result, reports, report);  // C2 receives the event after the report is ready.
  return result;
}

ScResult openIncidentReport(Graph const & g, ScAction & action, ScAddr incident)
{
  std::lock_guard<std::mutex> lock(reportingMutex);
  return finish(g, action, reportGraph(g, incident));
}

// C1: the sc-web command passes the incident as its first argument.
class IncidentReportAgent : public ScActionInitiatedAgent
{
public:
  ScAddr GetActionClass() const override
  {
    return showReport;
  }

  ScResult DoProgram(ScAction & action) override
  {
    return openIncidentReport(Graph(m_context), action, action.GetArgument(1));
  }
};

class ReportClosedIncidentAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return makeReport;
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    return openIncidentReport(Graph(m_context), action, event.GetOtherElement());
  }
};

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

std::string formatMinutes(Number minutes)
{
  if (!minutes || !std::isfinite(*minutes))
    return "не определено";

  char buffer[64];
  auto end = std::to_chars(buffer, buffer + sizeof(buffer), *minutes, std::chars_format::general, 12);
  std::string value(buffer, end.ptr);
  if (std::trunc(*minutes) != *minutes)
    return value + " минуты";
  int lastTwo = static_cast<int>(std::fmod(*minutes, 100));
  if (lastTwo >= 11 && lastTwo <= 14)
    return value + " минут";
  if (lastTwo % 10 == 1)
    return value + " минута";
  if (lastTwo % 10 >= 2 && lastTwo % 10 <= 4)
    return value + " минуты";
  return value + " минут";
}

// Recount distinct reported incidents for this equipment and fault, even on repeated delivery.
ScAddr refreshStatistics(Graph const & g, ScAddr device, ScAddr fault)
{
  size_t count = 0;
  Number minutes = 0.;
  for (auto incident : sources(g, device, "rrel_mon_location"))
  {
    if (faultClass(g, incident) != fault || !reportOf(g, incident).IsValid())
      continue;
    ++count;
    auto start = g.value(incident, "rrel_mon_incident_start");
    auto end = g.value(incident, "rrel_mon_incident_end");
    if (!start || !end || *end < *start)
      minutes.reset();
    else if (minutes)
      *minutes += *end - *start;
  }

  auto writeTotals = [&](ScAddr countLink, ScAddr durationLink)
  {
    g.ctx.SetLinkContent(countLink, std::to_string(count));
    g.ctx.SetLinkContent(durationLink, formatMinutes(minutes));
  };
  for (auto record : g.all(device, "rrel_mon_failure_statistics"))
  {
    if (g.one(record, "rrel_mon_fault_class") != fault)
      continue;
    auto countLink = g.one(record, "rrel_mon_case_count");
    auto durationLink = g.one(record, "rrel_mon_total_duration");
    auto view = g.one(record, "rrel_mon_report_graph");
    if (!countLink.IsValid() || !durationLink.IsValid() || !view.IsValid())
      return {};
    writeTotals(countLink, durationLink);
    return view;
  }

  auto record = g.ctx.GenerateSet();
  auto view = g.ctx.GenerateStructure();
  auto countLink = g.ctx.GenerateLink();
  auto durationLink = g.ctx.GenerateLink();
  writeTotals(countLink, durationLink);
  g.field(view, record, "rrel_mon_fault_class", fault);
  g.field(view, record, "rrel_mon_case_count", countLink);
  g.field(view, record, "rrel_mon_total_duration", durationLink);
  record.Append(view, g.key("rrel_mon_report_graph"));
  g.field(view, device, "rrel_mon_failure_statistics", record);
  return view;
}

ScResult openFailureStatistics(Graph const & g, ScAction & action, ScAddr input)
{
  std::lock_guard<std::mutex> lock(reportingMutex);
  if (!input.IsValid())
    return finish(g, action, {});
  auto report = contains(g, reports, input) ? input : reportOf(g, input);
  auto incident = g.one(report, "rrel_mon_incident");
  auto device = g.one(incident, "rrel_mon_location");
  if (!device.IsValid())
    return finish(g, action, {});
  auto fault = faultClass(g, incident);
  return finish(g, action, fault.IsValid() ? refreshStatistics(g, device, fault) : ScAddr::Empty);
}

// C2: the menu accepts either an incident or its published report.
class FailureStatisticsAgent : public ScActionInitiatedAgent
{
public:
  ScAddr GetActionClass() const override
  {
    return showStats;
  }

  ScResult DoProgram(ScAction & action) override
  {
    return openFailureStatistics(Graph(m_context), action, action.GetArgument(1));
  }
};

class ReportPublishedAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return updateStats;
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    return openFailureStatistics(Graph(m_context), action, event.GetOtherElement());
  }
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
      if (!device.IsValid())
        continue;
      auto fault = faultClass(g, incident);
      if (fault.IsValid() && refreshed.emplace(device.Hash(), fault.Hash()).second)
        refreshStatistics(g, device, fault);
    }
  }
  module.Agent<ReportClosedIncidentAgent>(resolved, escalated)
      ->Agent<ReportPublishedAgent>(reports)
      ->Agent<IncidentReportAgent>()
      ->Agent<FailureStatisticsAgent>();
}
}  // namespace monitoring
