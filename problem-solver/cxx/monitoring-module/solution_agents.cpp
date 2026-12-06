#include "solution_agents.hpp"

#include "graph.hpp"

#include <sc-memory/sc_module.hpp>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <vector>
#include <thread>

namespace monitoring
{
namespace
{
using Event = ScEventAfterGenerateOutgoingArc<ScType::ConstPermPosArc>;

ScKeynode const allowedAuto{"mon_solution_allowed_auto", ScType::ConstNodeClass};
ScKeynode const confirmedByOperator{"mon_solution_operator_confirmed", ScType::ConstNodeClass};
ScKeynode const applied{"mon_solution_applied", ScType::ConstNodeClass};
ScKeynode const noEffect{"mon_solution_no_effect", ScType::ConstNodeClass};
ScKeynode const personnel{"mon_incident_for_personnel", ScType::ConstNodeClass};
ScKeynode const resolved{"mon_resolved_incident", ScType::ConstNodeClass};
ScKeynode const normalSituation{"mon_normal_situation", ScType::ConstNodeClass};
ScKeynode const emergency{"emergency", ScType::ConstNodeClass};

ScKeynode const executeAction{"action_mon_execute_solution", ScType::ConstNodeClass};
ScKeynode const startVerificationAction{"action_mon_start_result_verification", ScType::ConstNodeClass};
ScKeynode const verifyAction{"action_mon_verify_solution_effect", ScType::ConstNodeClass};
ScKeynode const collectVerificationAction{"action_mon_collect_solution_verification", ScType::ConstNodeClass};
ScKeynode const analyzeAction{"action_mon_analyze_situation", ScType::ConstNodeClass};

std::mutex solutionMutex;

void attach(Graph const & g, ScAddr source, char const * role, ScAddr value)
{
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, source, value);
  g.ctx.GenerateConnector(ScType::ConstPermPosArc, g.key(role), arc);
}

bool hasMember(Graph const & g, ScAddr cls, ScAddr item)
{
  return item.IsValid() && g.ctx.CheckConnector(cls, item, ScType::ConstPermPosArc);
}

void memberOnce(Graph const & g, ScAddr cls, ScAddr item)
{
  if (!hasMember(g, cls, item))
    g.ctx.GenerateConnector(ScType::ConstPermPosArc, cls, item);
}

ScAddr fail(Graph const & g, ScAddr action, char const * reason)
{
  auto result = g.ctx.GenerateStructure();
  g.field(result, action, "rrel_mon_failure_reason", g.key(reason));
  return result;
}

std::optional<double> latestSampleTime(Graph const & g, ScAddr sensor)
{
  auto samples = g.all(sensor, "rrel_mon_sample");
  if (samples.empty())
    return {};

  std::optional<double> latest;
  for (auto sample : samples)
  {
    auto time = g.value(sample, "rrel_mon_time");
    if (!time)
      return {};
    if (!latest || *time > *latest)
      latest = *time;
  }
  return latest;
}

double currentTimeMinutes()
{
  using namespace std::chrono;
  return duration<double, std::ratio<60>>(system_clock::now().time_since_epoch()).count();
}

bool resultContainsClass(Graph const & g, ScAddr result, ScAddr cls)
{
  if (!result.IsValid())
    return false;
  auto it = g.ctx.CreateIterator3(cls, ScType::ConstPermPosArc, ScType::ConstNode);
  while (it->Next())
    if (g.ctx.CheckConnector(result, it->Get(1), ScType::ConstPermPosArc))
      return true;
  return false;
}

bool hasFreshReadings(Graph const & g, ScAddr verification)
{
  auto baselineRecords = g.all(verification, "rrel_mon_baseline");
  if (baselineRecords.empty())
    return false;

  for (auto record : baselineRecords)
  {
    auto sensor = g.one(record, "rrel_mon_baseline_sensor");
    auto oldTime = g.value(record, "rrel_mon_baseline_time");
    auto newTime = latestSampleTime(g, sensor);
    if (!sensor.IsValid() || !oldTime || !newTime || *newTime <= *oldTime)
      return false;
  }
  return true;
}

void finishIncident(Graph const & g, ScAddr incident, ScAddr solution, bool wasResolved, bool unknown)
{
  auto result = g.ctx.GenerateStructure();
  if (wasResolved)
  {
    g.field(result, solution, "rrel_mon_effect", g.key("mon_effect_confirmed"));
    memberOnce(g, resolved, incident);
    return;
  }

  if (unknown)
  {
    // Недостаточно данных для повторного анализа — сразу передаём персоналу.
    g.field(result, solution, "rrel_mon_effect", g.key("mon_effect_unknown"));
    memberOnce(g, personnel, incident);
  }
  else
  {
    // Эффекта нет: B2 сам подберёт следующий вариант или эскалирует при исчерпании.
    g.field(result, solution, "rrel_mon_effect", g.key("mon_effect_not_confirmed"));
    memberOnce(g, noEffect, solution);
  }
}

// B4: model execution. It records command steps in SC-memory; it does not operate equipment.
class SolutionExecutionAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return executeAction;
  }

  bool CheckInitiationCondition(Event const & event) override
  {
    auto solution = event.GetOtherElement();
    Graph g(m_context);
    if (!solution.IsValid() || hasMember(g, applied, solution))
      return false;
    return hasMember(g, allowedAuto, solution) || hasMember(g, confirmedByOperator, solution);
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(solutionMutex);
    Graph g(m_context);
    auto solution = event.GetOtherElement();

    if (hasMember(g, applied, solution))
      return action.FinishSuccessfully();

    auto incident = g.one(solution, "rrel_mon_situation");
    auto commands = g.all(solution, "rrel_mon_command");
    if (!incident.IsValid() || commands.empty())
    {
      auto result = fail(g, solution, "mon_insufficient");
      memberOnce(g, g.key("mon_solution_execution_failed"), solution);
      action.SetResult(result);
      return action.FinishUnsuccessfully();
    }

    // Validate the entire plan before publishing any successful execution record.
    for (auto command : commands)
      if (!g.one(command, "rrel_mon_target_device").IsValid())
      {
        auto result = fail(g, solution, "mon_insufficient");
        memberOnce(g, g.key("mon_solution_execution_failed"), solution);
        action.SetResult(result);
        return action.FinishUnsuccessfully();
      }

    auto result = m_context.GenerateStructure();
    for (auto command : commands)
    {
      auto step = m_context.GenerateNode(ScType::ConstNode);
      g.field(result, incident, "rrel_mon_execution", step);
      g.field(result, step, "rrel_mon_time", g.numeric(currentTimeMinutes()));
      g.field(result, step, "rrel_mon_applied_solution", solution);
      g.field(result, step, "rrel_mon_command", command);
      g.field(result, step, "rrel_mon_target_device", g.one(command, "rrel_mon_target_device"));
      memberOnce(g, g.key("mon_action_executed_successfully"), step);
    }

    // Publish only after all modelled command steps have been recorded.
    memberOnce(g, applied, solution);
    action.SetResult(result);
    return action.FinishSuccessfully();
  }
};

// An event on "variant applied" starts the verification action.
class StartSolutionVerificationAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return startVerificationAction;
  }

  bool CheckInitiationCondition(Event const & event) override
  {
    auto solution = event.GetOtherElement();
    return solution.IsValid() && hasMember(Graph(m_context), applied, solution);
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    auto verification = m_context.GenerateAction(verifyAction);
    verification.SetArgument(1, event.GetOtherElement());
    verification.Initiate();
    return action.FinishSuccessfully();
  }
};

// B5 starts the existing A1-A6 analysis pipeline and waits asynchronously for its completion.
class SolutionEffectVerificationAgent : public ScActionInitiatedAgent
{
public:
  ScAddr GetActionClass() const override
  {
    return verifyAction;
  }

  ScResult DoProgram(ScAction & action) override
  {
    Graph g(m_context);
    auto solution = action.GetArgument(1);
    auto incident = g.one(solution, "rrel_mon_situation");
    auto snapshot = g.one(incident, "rrel_mon_source_observation");

    if (!solution.IsValid() || !incident.IsValid() || !snapshot.IsValid())
    {
      auto result = fail(g, action, "mon_insufficient");
      if (incident.IsValid())
        finishIncident(g, incident, solution, false, true);
      action.SetResult(result);
      return action.FinishSuccessfully();
    }

    auto baseline = m_context.GenerateStructure();
    auto sensors = g.all(snapshot, "rrel_mon_sensor");
    if (sensors.empty())
    {
      auto result = fail(g, action, "mon_insufficient");
      finishIncident(g, incident, solution, false, true);
      action.SetResult(result);
      return action.FinishSuccessfully();
    }

    for (auto sensor : sensors)
    {
      auto time = latestSampleTime(g, sensor);
      if (!time)
      {
        auto result = fail(g, action, "mon_insufficient");
        finishIncident(g, incident, solution, false, true);
        action.SetResult(result);
        return action.FinishSuccessfully();
      }

      auto record = m_context.GenerateNode(ScType::ConstNode);
      g.field(baseline, record, "rrel_mon_baseline_sensor", sensor);
      g.field(baseline, record, "rrel_mon_baseline_time", g.numeric(*time));
      g.field(baseline, action, "rrel_mon_baseline", record);
    }

    attach(g, action, "rrel_mon_solution", solution);
    attach(g, action, "rrel_mon_situation", incident);
    attach(g, action, "rrel_mon_snapshot", snapshot);
    
    // Модельное исполнение не меняет показания. Ждём появления свежих отсчётов
    // (их пишет имитатор восстановления), но не дольше отведённого времени.
    auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < deadline && !hasFreshReadings(g, action))
      std::this_thread::sleep_for(std::chrono::milliseconds(200));

    auto analysis = m_context.GenerateAction(analyzeAction);
    analysis.SetArgument(1, snapshot);
    attach(g, analysis, "rrel_mon_parent", action);
    analysis.Initiate();

    return ScActionInitiatedAgent::DoProgram(action);
  }
};

// The existing CollectAnalysisCommand finishes action_mon_analyze_situation.
// This listener receives that event and evaluates the fresh classification.
class CollectSolutionVerificationAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return collectVerificationAction;
  }

  ScAddr GetEventSubscriptionElement() const override
  {
    return ScKeynodes::action_finished;
  }

  bool CheckInitiationCondition(Event const & event) override
  {
    auto completed = event.GetOtherElement();
    if (!m_context.CheckConnector(analyzeAction, completed, ScType::ConstPermPosArc))
      return false;
    auto parent = Graph(m_context).one(completed, "rrel_mon_parent");
    return parent.IsValid() && m_context.CheckConnector(verifyAction, parent, ScType::ConstPermPosArc);
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    Graph g(m_context);
    auto analysis = m_context.ConvertToAction(event.GetOtherElement());
    auto verification = m_context.ConvertToAction(g.one(analysis, "rrel_mon_parent"));
    auto solution = g.one(verification, "rrel_mon_solution");
    auto incident = g.one(verification, "rrel_mon_situation");
    auto fresh = hasFreshReadings(g, verification);
    auto classification = analysis.GetResult();

    bool isNormal = fresh && analysis.IsFinishedSuccessfully()
                    && resultContainsClass(g, classification, normalSituation);
    bool isEmergency = fresh && analysis.IsFinishedSuccessfully()
                       && resultContainsClass(g, classification, emergency);

    if (isNormal)
      finishIncident(g, incident, solution, true, false);
    else if (isEmergency)
      finishIncident(g, incident, solution, false, false);
    else
      finishIncident(g, incident, solution, false, true);

    auto result = m_context.GenerateStructure();
    if (classification.IsValid())
      g.merge(result, classification);
    g.field(result, solution, "rrel_mon_effect",
            g.key(isNormal ? "mon_effect_confirmed" :
                  isEmergency ? "mon_effect_not_confirmed" : "mon_effect_unknown"));

    verification.SetResult(result);
    verification.FinishSuccessfully();
    return action.FinishSuccessfully();
  }
};

}  // namespace

void registerSolutionAgents(ScModule & module)
{
  module.Agent<SolutionExecutionAgent>(allowedAuto, confirmedByOperator)
      ->Agent<StartSolutionVerificationAgent>(applied)
      ->Agent<SolutionEffectVerificationAgent>()
      ->Agent<CollectSolutionVerificationAgent>();
}

}  // namespace monitoring
