#include "KbVerificationAgent.hpp"
#include "keynodes/Keynodes.hpp"
#include <sc-memory/sc_action.hpp>
#include <sc-memory/sc_keynodes.hpp>
#include <sc-memory/sc_result.hpp>
#include <sc-memory/sc_event_wait.hpp>
#include <chrono>
#include <thread>

KbVerificationAgent::KbVerificationAgent()
{
  m_logger = utils::ScLogger(utils::ScLogger::ScLogType::Console, "", utils::ScLogLevel::Debug);
}

ScAddr KbVerificationAgent::GetActionClass() const { return Keynodes::action_verify_kb_fragment; }

size_t KbVerificationAgent::CountResults(ScAddr const & a)
{
  size_t n = 0;
  auto it = m_context.CreateIterator5(a, ScType::ConstCommonArc, ScType::Unknown, ScType::ConstPermPosArc, ScKeynodes::nrel_result);
  while (it->Next()) ++n;
  return n;
}

size_t KbVerificationAgent::CountMembers(ScAddr const & s)
{
  size_t n = 0;
  auto it = m_context.CreateIterator3(s, ScType::ConstPermPosArc, ScType::Unknown);
  while (it->Next()) ++n;
  return n;
}

void KbVerificationAgent::WaitResults(ScAddr const & a)
{
  using namespace std::chrono;
  auto const start = steady_clock::now();
  auto lastChange = start;
  size_t last = 0;
  while (true)
  {
    size_t const n = CountResults(a);
    auto const now = steady_clock::now();
    if (n != last) { last = n; lastChange = now; }
    if (n > 0 && duration_cast<milliseconds>(now - lastChange).count() >= 300) break;
    if (duration_cast<milliseconds>(now - start).count() >= 3000) break;
    std::this_thread::sleep_for(milliseconds(50));
  }
}

void KbVerificationAgent::AddRole(ScAddr const & from, ScAddr const & to, ScAddr const & role, ScStructure & report)
{
  ScAddr const arc = m_context.GenerateConnector(ScType::ConstPermPosArc, from, to);
  ScAddr const roleArc = m_context.GenerateConnector(ScType::ConstPermPosArc, role, arc);
  report << from << arc << to << role << roleArc;
}

bool KbVerificationAgent::HasRemarks(ScAddr const & res)
{
  if (m_context.CheckConnector(res, Keynodes::rrel_convention_violation, ScType::ConstPermPosArc)) return true;
  if (m_context.CheckConnector(res, Keynodes::concept_contradiction, ScType::ConstPermPosArc)) return true;
  if (m_context.CheckConnector(res, Keynodes::rrel_missing_translation, ScType::ConstPermPosArc)) return true;
  return false; // позже добавить маркеры completeness
}

void KbVerificationAgent::CollectElements(ScAddr const & node, ScAddrUnorderedSet & seen, std::vector<ScAddr> & out)
{
  if (!seen.insert(node).second) return; // защита от циклов структур

  auto const isCheckable = [this](ScAddr const & m, ScType const & t) {
    // основное: по sc-типу узла (парсер переводит "<- sc_node_class" и т.п. в тип)
    if (ScType::ConstNodeClass.CanExtendTo(t)
        || ScType::ConstNodeRole.CanExtendTo(t)
        || ScType::ConstNodeNonRole.CanExtendTo(t))
      return true;
    // запасное: по явному членству в классах (если в БЗ оно есть дугой)
    return m_context.CheckConnector(Keynodes::sc_node_class, m, ScType::ConstPermPosArc)
        || m_context.CheckConnector(Keynodes::sc_node_role_relation, m, ScType::ConstPermPosArc)
        || m_context.CheckConnector(Keynodes::sc_node_non_role_relation, m, ScType::ConstPermPosArc)
        || m_context.CheckConnector(Keynodes::subject_domain, m, ScType::ConstPermPosArc);
  };

  auto it = m_context.CreateIterator3(node, ScType::ConstPermPosArc, ScType::Unknown);
  while (it->Next())
  {
    ScAddr const m = it->Get(2);
    ScType const t = m_context.GetElementType(m);

    if (!t.IsNode() || t.IsLink()) continue; // ссылки и дуги пропускаем
    if (ScType::ConstNodeStructure.CanExtendTo(t))
    {
      CollectElements(m, seen, out); // вложенные структуры/разделы/предметные области
      continue;
    }
    if (isCheckable(m, t) && seen.insert(m).second)
    {
      out.push_back(m);
      m_logger.Info("collected element: ", m_context.GetElementSystemIdentifier(m));
    }
  }
}

ScResult KbVerificationAgent::DoProgram(ScAction & action)
{
  m_logger.Info("ORCHESTRATOR VERSION 2");
  auto const & [fragment] = action.GetArguments<1>();
  if (!m_context.IsElement(fragment))
    return action.FinishWithError();

  std::vector<ScAddr> elements;
  ScAddrUnorderedSet seen;
  CollectElements(fragment, seen, elements);
  m_logger.Info("Elements to check: ", elements.size());

  ScStructure summary = m_context.GenerateStructure();
  bool foundAny = false, partial = false;

  // for (ScAddr const & el : elements)
  // {
  //   ScAction sub = m_context.GenerateAction(Keynodes::action_evaluate_kb_element_correctness);
  //   ScAddr const inst = sub;
  //   sub.SetArgument(1, el);          // rrel_1 (именно 1, не 0)
  //   sub.Initiate();
  //   WaitResults(inst);

  //   size_t nres = 0;
  //   auto r = m_context.CreateIterator5(inst, ScType::ConstCommonArc, ScType::Unknown, ScType::ConstPermPosArc, ScKeynodes::nrel_result);
  //   while (r->Next())
  //   {
  //     ++nres;
  //     ScAddr const res = r->Get(2);
  //     summary << res;
  //     if (CountMembers(res) == 0) { partial = true; continue; }
  //     if (HasRemarks(res)) foundAny = true;
  //   }
  //   if (nres == 0) partial = true;
  //   if (!sub.IsFinished()) sub.FinishSuccessfully();
  // }

  for (ScAddr const & el : elements)
  {
    m_logger.Info("Checking element: ", m_context.GetElementSystemIdentifier(el));
    ScAction sub = m_context.GenerateAction(Keynodes::action_evaluate_kb_element_correctness);
    ScAddr const inst = sub;
    sub.SetArgument(1, el);
    sub.Initiate();
    WaitResults(inst);
    
    size_t nres = 0;
    auto r = m_context.CreateIterator5(inst, ScType::ConstCommonArc, ScType::Unknown, ScType::ConstPermPosArc, ScKeynodes::nrel_result);
    while (r->Next())
    {
      ++nres;
      ScAddr const res = r->Get(2);
      size_t const members = CountMembers(res);
      m_logger.Info("  Result structure has ", members, " members");
      summary << res;
      if (members == 0) { partial = true; continue; }
      if (HasRemarks(res)) 
      { 
        foundAny = true; 
        m_logger.Info("  -> Remarks detected in this result"); 
      }
    }
    if (nres == 0) 
    { 
      partial = true; 
      m_logger.Info("  -> No results returned by agents"); 
    }
    if (!sub.IsFinished()) sub.FinishSuccessfully();
  }

    // Подзадача «составить сводный отчет верификации»: фрагмент + сводка результатов
  ScAction reportAction = m_context.GenerateAction(Keynodes::action_compose_verification_report);
  ScAddr const reportInst = reportAction;
  reportAction.SetArgument(1, fragment);
  reportAction.SetArgument(2, summary);
  reportAction.Initiate();
  WaitResults(reportInst);

  ScAddr verificationReport = ScAddr::Empty;
  auto rr = m_context.CreateIterator5(
      reportInst, ScType::ConstCommonArc, ScType::Unknown, ScType::ConstPermPosArc, ScKeynodes::nrel_result);
  if (rr->Next())
    verificationReport = rr->Get(2);
  if (!reportAction.IsFinished())
    reportAction.FinishSuccessfully();
  if (!verificationReport.IsValid())
    partial = true;  // отчётный агент не откликнулся — проверка завершена не полностью

  m_logger.Info("foundAny=", foundAny, " partial=", partial);
  ScStructure report = m_context.GenerateStructure();
  AddRole(action, partial ? Keynodes::concept_verification_partial : Keynodes::concept_verification_finished,
          Keynodes::rrel_verification_status, report);
  AddRole(action, foundAny ? Keynodes::concept_violations_found : Keynodes::concept_violations_not_found,
          Keynodes::rrel_verification_result, report);
  AddRole(action, verificationReport.IsValid() ? verificationReport : summary,
          Keynodes::rrel_verification_report, report);
  action.SetResult(report);
  return action.FinishSuccessfully();
}
