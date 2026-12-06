#include "solving.hpp"
#include "graph.hpp"

#include <algorithm>
#include <mutex>
#include <iostream>

namespace monitoring
{
namespace
{
using Event = ScEventAfterGenerateOutgoingArc<ScType::ConstPermPosArc>;
ScKeynode const emergency{"emergency", ScType::ConstNodeClass};
ScKeynode const escalated{"mon_incident_for_personnel", ScType::ConstNodeClass};
ScKeynode const messages{"mon_operator_message", ScType::ConstNodeClass};
ScKeynode const notify{"action_mon_notify_operator", ScType::ConstNodeClass};
// Membership arcs of the two trigger classes may appear for the same situation at the same time.
std::mutex solvingMutex;

// B2
ScKeynode const searchAction{"action_mon_search_solution", ScType::ConstNodeClass};
ScKeynode const awaitingValidation{"mon_solution_awaiting_validation", ScType::ConstNodeClass};
ScKeynode const rejectedOption{"mon_solution_rejected", ScType::ConstNodeClass};
ScKeynode const autoAllowed{"mon_solution_allowed_auto", ScType::ConstNodeClass};
ScKeynode const awaitingOperator{"mon_solution_awaiting_operator", ScType::ConstNodeClass};
ScKeynode const confirmedOption{"mon_solution_operator_confirmed", ScType::ConstNodeClass};
ScKeynode const appliedOption{"mon_solution_applied", ScType::ConstNodeClass};
ScKeynode const ineffectiveOption{"mon_solution_no_effect", ScType::ConstNodeClass};
ScKeynode const executionFailed{"mon_solution_execution_failed", ScType::ConstNodeClass};

// B3
ScKeynode const validateAction{"action_mon_validate_solution", ScType::ConstNodeClass};
ScKeynode const confirmAction{"action_mon_confirm_solution", ScType::ConstNodeClass};

bool contains(Graph const & g, ScAddr set, ScAddr item)
{
  return item.IsValid() && g.ctx.CheckConnector(set, item, ScType::ConstPermPosArc);
}

ScAddr messageOf(Graph const & g, ScAddr situation)
{
  auto it = g.ctx.CreateIterator5(
      ScType::ConstNode, ScType::ConstPermPosArc, situation, ScType::ConstPermPosArc, g.key("rrel_mon_about_situation"));
  while (it->Next())
    if (contains(g, messages, it->Get(0)))
      return it->Get(0);
  return {};
}

// Escalation changes what the operator must do, so the field is replaced instead of duplicated.
void requireAction(Graph const & g, ScAddr view, ScAddr message, ScAddr wanted)
{
  auto label = g.key("rrel_mon_required_action");
  auto it = g.ctx.CreateIterator5(message, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, label);
  bool present = false;
  ScAddrVector outdated;
  while (it->Next())
  {
    if (it->Get(2) == wanted)
      present = true;
    else
      outdated.push_back(it->Get(1));
  }
  for (auto arc : outdated)
    g.ctx.EraseElement(arc);
  if (present)
    return;
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, message, wanted);
  auto attr = g.ctx.GenerateConnector(ScType::ConstPermPosArc, label, arc);
  for (auto element : {message, arc, wanted, label, attr})
    g.ctx.GenerateConnector(ScType::ConstPermPosArc, view, element);
}

ScAddr messageGraph(Graph const & g, ScAddr situation)
{
  if (!situation.IsValid() || !g.ctx.GetElementType(situation).IsNode())
    return {};
  auto wanted =
      contains(g, escalated, situation) ? g.key("mon_personnel_intervention") : g.key("action_mon_confirm_solution");
  auto message = messageOf(g, situation);
  if (message.IsValid())
  {
    auto view = g.one(message, "rrel_mon_message_graph");
    if (view.IsValid())
      requireAction(g, view, message, wanted);
    return view;
  }
  auto criticality = g.one(situation, "rrel_mon_criticality");
  if (!criticality.IsValid())
    criticality = g.key("mon_unknown");
  message = g.ctx.GenerateNode(ScType::ConstNode);
  auto view = g.ctx.GenerateStructure();
  g.field(view, message, "rrel_mon_about_situation", situation);
  g.field(view, message, "rrel_mon_message_criticality", criticality);
  g.field(view, message, "rrel_mon_required_action", wanted);
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, message, view);
  g.ctx.GenerateConnector(ScType::ConstPermPosArc, g.key("rrel_mon_message_graph"), arc);
  // Publish the class last: an observer can already read the whole message.
  g.member(view, messages, message);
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

class OperatorNotificationAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return notify;
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(solvingMutex);
    Graph g(m_context);
    return finish(g, action, messageGraph(g, event.GetOtherElement()));
  }
};

// Unique fault class of the situation (subclass of emergency), as in reporting.cpp.
ScAddr faultClass(Graph const & g, ScAddr situation)
{
  auto classes = g.ctx.CreateIterator3(ScType::ConstNodeClass, ScType::ConstPermPosArc, situation);
  ScAddrSet matches;
  while (classes->Next())
  {
    auto cls = classes->Get(0);
    auto sub = g.ctx.CreateIterator5(
        emergency, ScType::ConstCommonArc, cls, ScType::ConstPermPosArc, ScKeynodes::nrel_inclusion);
    if (sub->Next())
      matches.insert(cls);
  }
  return matches.size() == 1 ? *matches.begin() : ScAddr::Empty;
}

ScAddr rankRole(Graph const & g, size_t index)
{
  return g.ctx.SearchElementBySystemIdentifier("rrel_" + std::to_string(index + 1));
}

ScAddr optionAt(Graph const & g, ScAddr list, ScAddr role)
{
  auto it = g.ctx.CreateIterator5(list, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, role);
  return it->Next() ? it->Get(2) : ScAddr::Empty;
}

bool inState(Graph const & g, ScAddr option, std::initializer_list<ScAddr> states)
{
  for (auto cls : states)
    if (contains(g, cls, option))
      return true;
  return false;
}

bool used(Graph const & g, ScAddr option)
{
  return inState(g, option, {awaitingValidation, rejectedOption, ineffectiveOption, autoAllowed,
                             awaitingOperator, confirmedOption, appliedOption, executionFailed});
}

bool hasInFlight(Graph const & g, ScAddr list)
{
  for (size_t i = 0;; ++i)
  {
    auto role = rankRole(g, i);
    if (!role.IsValid()) break;
    auto option = optionAt(g, list, role);
    if (!option.IsValid()) break;
    bool terminal = inState(g, option, {rejectedOption, ineffectiveOption, executionFailed, appliedOption});
    if (!terminal && inState(g, option, {awaitingValidation, autoAllowed, awaitingOperator, confirmedOption}))
      return true;
  }
  return false;
}

ScAddr nextUnused(Graph const & g, ScAddr list)
{
  for (size_t i = 0;; ++i)
  {
    auto role = rankRole(g, i);
    if (!role.IsValid())
      break;
    auto option = optionAt(g, list, role);
    if (!option.IsValid())
      break;
    if (!used(g, option))
      return option;
  }
  return {};
}

// Отбираем только эталонные решения: экземпляры вариантов тоже несут
// «решение для класса», но прототипами не являются.
ScAddrVector solutionsFor(Graph const & g, ScAddr cls)
{
  ScAddrVector result;
  auto it = g.ctx.CreateIterator5(
      ScType::ConstNode, ScType::ConstPermPosArc, cls, ScType::ConstPermPosArc,
      g.key("rrel_mon_solution_for_class"));
  while (it->Next())
  {
    auto candidate = it->Get(0);
    if (!g.all(candidate, "rrel_mon_solution_prototype").empty())
      continue;
    if (std::find(result.begin(), result.end(), candidate) == result.end())
      result.push_back(candidate);
  }
  return result;
}

// Build the ranked list of per-situation option instances (spec constructions 1-3).
ScAddr buildList(Graph const & g, ScAddr situation, ScAddr cls)
{
    auto solutions = solutionsFor(g, cls);
  std::sort(solutions.begin(), solutions.end(), [&](ScAddr a, ScAddr b) {
    auto sa = g.value(a, "rrel_mon_applicability"), sb = g.value(b, "rrel_mon_applicability");
    return (sa ? *sa : -1.0) > (sb ? *sb : -1.0);
  });

  auto list = g.ctx.GenerateNode(ScType::ConstNode);
  auto view = g.ctx.GenerateStructure();
  g.field(view, situation, "rrel_mon_solution_list", list);
  size_t rank = 0;
  for (auto canonical : solutions)
  {
    auto option = g.ctx.GenerateNode(ScType::ConstNode);
    g.field(view, option, "rrel_mon_situation", situation);
    g.field(view, option, "rrel_mon_solution_prototype", canonical);
    g.field(view, option, "rrel_mon_solution_for_class", cls);
    if (auto score = g.value(canonical, "rrel_mon_applicability"))
      g.field(view, option, "rrel_mon_applicability", g.numeric(*score));
    for (auto command : g.all(canonical, "rrel_mon_command"))
      g.field(view, option, "rrel_mon_command", command);
    if (auto role = rankRole(g, rank); role.IsValid())
    {
      auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, list, option);
      auto attr = g.ctx.GenerateConnector(ScType::ConstPermPosArc, role, arc);
      view << list << arc << option << role << attr;
    }
    ++rank;
  }
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, list, view);
  g.ctx.GenerateConnector(ScType::ConstPermPosArc, g.key("rrel_mon_options_graph"), arc);
  return list;
}

ScAddr searchGraph(Graph const & g, ScAddr situation)
{
  if (!situation.IsValid() || !g.ctx.GetElementType(situation).IsNode())
    return {};
  auto cls = faultClass(g, situation);
  if (!cls.IsValid())
    return {};
  auto list = g.one(situation, "rrel_mon_solution_list");
  if (!list.IsValid())
    list = buildList(g, situation, cls);
  auto view = g.one(list, "rrel_mon_options_graph");
  if (!view.IsValid())
    return {};
  if (hasInFlight(g, list))  // an option is already being processed; do not dispatch another
    return view;
  auto option = nextUnused(g, list);
  if (!option.IsValid())
  {
    g.ctx.GenerateConnector(ScType::ConstPermPosArc, escalated, situation);  // options exhausted
    return view;
  }
  // Construction 4, published last so B3 sees the complete option context.
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, awaitingValidation, option);
  for (auto e : {ScAddr(awaitingValidation), arc, option})
    g.ctx.GenerateConnector(ScType::ConstPermPosArc, view, e);
  return view;
}

class SolutionSearchAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override
  {
    return searchAction;
  }

  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(solvingMutex);
    Graph g(m_context);
    auto element = event.GetOtherElement();
    // Re-trigger arrives on an option instance; map it back to its situation.
    auto situation = g.one(element, "rrel_mon_situation");
    if (!situation.IsValid())
      situation = element;  // emergency trigger: element is the situation itself
    return finish(g, action, searchGraph(g, situation));
  }
};

void publishState(Graph const & g, ScAddr view, ScAddr cls, ScAddr option)
{
  auto arc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, cls, option);
  for (auto e : {cls, arc, option})
    g.ctx.GenerateConnector(ScType::ConstPermPosArc, view, e);
}

// Снимаем с варианта принадлежность классу состояния.
// Дуги собираем до удаления, чтобы не инвалидировать итератор.
void clearState(Graph const & g, ScAddr cls, ScAddr option)
{
  auto it = g.ctx.CreateIterator3(cls, ScType::ConstPermPosArc, option);
  ScAddrVector outdated;
  while (it->Next())
    outdated.push_back(it->Get(1));
  for (auto arc : outdated)
    g.ctx.EraseElement(arc);
}

ScAddr validationGraph(Graph const & g, ScAddr option)
{
  if (!option.IsValid() || !g.ctx.GetElementType(option).IsNode())
    return {};
  if (inState(g, option, {rejectedOption, autoAllowed, awaitingOperator, confirmedOption,
                          appliedOption, ineffectiveOption, executionFailed}))
    return g.one(option, "rrel_mon_validation_graph");

  auto situation = g.one(option, "rrel_mon_situation");
  auto snapshot = g.one(situation, "rrel_mon_source_observation");
  auto state = g.one(snapshot, "rrel_mon_state_input");
  auto commands = g.all(option, "rrel_mon_command");

  ScAddr reason;
  bool highRisk = false;
  if (commands.empty())
    reason = g.key("mon_insufficient");
  for (auto command : commands)
  {
    if (reason.IsValid()) break;
    auto device = g.one(command, "rrel_mon_target_device");
    if (!device.IsValid()) { reason = g.key("mon_insufficient"); break; }
    if (!g.all(device, "rrel_mon_active_lock").empty()) { reason = g.key("mon_lock_active"); break; }
    auto allowed = g.all(command, "rrel_mon_allowed_state");
    if (!allowed.empty() && state.IsValid()
        && std::find(allowed.begin(), allowed.end(), state) == allowed.end())
    { reason = g.key("mon_state_forbidden"); break; }
    if (g.one(command, "rrel_mon_command_risk") != g.key("mon_risk_low"))
      highRisk = true;
  }

  auto view = g.ctx.GenerateStructure();
  if (reason.IsValid())
  {
    g.field(view, option, "rrel_mon_permissibility", g.key("mon_not_permissible"));
    g.field(view, option, "rrel_mon_rejection_reason", reason);
  }
  else
  {
    g.field(view, option, "rrel_mon_permissibility", g.key("mon_permissible"));
    g.field(view, option, "rrel_mon_risk", g.key(highRisk ? "mon_risk_high" : "mon_risk_low"));
  }
  auto varc = g.ctx.GenerateConnector(ScType::ConstPermPosArc, option, view);
  g.ctx.GenerateConnector(ScType::ConstPermPosArc, g.key("rrel_mon_validation_graph"), varc);

  // Удаляем старое состояние: вариант ожидает проверки.
    // Это необходимо делать и при успешной проверке, и при отклонении.
    clearState(g, awaitingValidation, option);

    if (reason.IsValid())
    {
        publishState(g, view, rejectedOption, option);
    }
    else
    {
        bool critical =
            g.one(situation, "rrel_mon_criticality") == g.key("mon_critical");

        publishState(
            g,
            view,
            (!highRisk && !critical) ? autoAllowed : awaitingOperator,
            option
        );
    }

    return view;
}

class SolutionValidationAgent : public ScAgent<Event>
{
public:
  ScAddr GetActionClass() const override { return validateAction; }
  ScResult DoProgram(Event const & event, ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(solvingMutex);
    return finish(Graph(m_context), action, validationGraph(Graph(m_context), event.GetOtherElement()));
  }
};

// Команда оператора: подтверждает вариант, ожидающий подтверждения (триггер для B4).
class ConfirmSolutionCommand : public ScActionInitiatedAgent
{
public:
  ScAddr GetActionClass() const override { return confirmAction; }
  ScResult DoProgram(ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(solvingMutex);
    Graph g(m_context);
    auto option = action.GetArgument(1);
    if (!contains(g, awaitingOperator, option))
      return finish(g, action, {});
    auto view = g.ctx.GenerateStructure();

    // Удаляем предыдущее состояние: ожидает подтверждения оператора.
    clearState(g, awaitingOperator, option);

    // Публикуем новое состояние: подтверждено оператором.
    publishState(g, view, confirmedOption, option);

    return finish(g, action, view);
  }
};

ScKeynode const simulateAction{"action_mon_simulate_recovery", ScType::ConstNodeClass};

// Имитатор эффекторного агента: оборудование отработало команду, показания вернулись в норму.
class SimulateRecoveryCommand : public ScActionInitiatedAgent
{
public:
  ScAddr GetActionClass() const override { return simulateAction; }

  ScResult DoProgram(ScAction & action) override
  {
    std::lock_guard<std::mutex> lock(solvingMutex);
    Graph g(m_context);
    auto situation = action.GetArgument(1);
    auto snapshot = g.one(situation, "rrel_mon_source_observation");
    auto channels = g.all(snapshot, "rrel_mon_sensor");
    if (channels.empty())
      return finish(g, action, {});

    auto view = g.ctx.GenerateStructure();
    for (auto channel : channels)
    {
      Number latest;
      for (auto sample : g.all(channel, "rrel_mon_sample"))
        if (auto t = g.value(sample, "rrel_mon_time"))
          if (!latest || *t > *latest)
            latest = *t;
      auto low = g.value(g.one(channel, "rrel_mon_low"), "rrel_mon_value");
      auto high = g.value(g.one(channel, "rrel_mon_high"), "rrel_mon_value");
      if (!latest || !low || !high)
        continue;
      auto sample = g.ctx.GenerateNode(ScType::ConstNode);
      g.field(view, channel, "rrel_mon_sample", sample);
      g.field(view, sample, "rrel_mon_time", g.numeric(*latest + 5));
      g.field(view, sample, "rrel_mon_value", g.numeric((*low + *high) / 2));
    }
    return finish(g, action, view);
  }
};

}  // namespace

void registerSolvingAgents(ScModule & module)
{
  // Loading an existing sc-memory does not replay the arcs that were present when it was saved.
  ScAgentContext context;
  if (context.SearchElementBySystemIdentifier("rrel_mon_about_situation").IsValid())
  {
    Graph g(context);
    for (ScAddr terminal : {ScAddr(emergency), ScAddr(escalated)})
    {
      auto situations = context.CreateIterator3(terminal, ScType::ConstPermPosArc, ScType::ConstNode);
      while (situations->Next())
        messageGraph(g, situations->Get(2));
    }
  }
  module.Agent<OperatorNotificationAgent>(emergency, escalated)
    ->Agent<SolutionSearchAgent>(emergency, rejectedOption, ineffectiveOption, executionFailed)
    ->Agent<SolutionValidationAgent>(awaitingValidation)
    ->Agent<ConfirmSolutionCommand>()
    ->Agent<SimulateRecoveryCommand>();
}
}  // namespace monitoring
