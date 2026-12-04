#include "KbElementCorrectnessAgent.hpp"
#include "keynodes/Keynodes.hpp"

#include <sc-memory/sc_result.hpp>
#include <sc-memory/sc_structure.hpp>

KbElementCorrectnessAgent::KbElementCorrectnessAgent()
{
  m_logger = utils::ScLogger(
      utils::ScLogger::ScLogType::File, "logs/KbElementCorrectnessAgent.log", utils::ScLogLevel::Debug);
}

ScAddr KbElementCorrectnessAgent::GetActionClass() const
{
  return Keynodes::action_evaluate_kb_element_correctness;
}

// Есть ли у элемента связка "element ==общая дуга==> sc-ссылка", помеченная отношением relation?
// Так устроены идентификаторы, определения и т.п.
bool KbElementCorrectnessAgent::HasLinkRelation(ScAddr const & element, ScAddr const & relation)
{
  auto it = m_context.CreateIterator5(
      element, ScType::ConstCommonArc, ScType::ConstNodeLink, ScType::ConstPermPosArc, relation);
  return it->Next();
}

bool KbElementCorrectnessAgent::IsSubjectDomain(ScAddr const & node)
{
  return m_context.CreateIterator3(Keynodes::subject_domain, ScType::ConstPermPosArc, node)->Next();
}

// Входит ли элемент хотя бы в один раздел, принадлежащий предметной области
bool KbElementCorrectnessAgent::InSubjectDomain(ScAddr const & element)
{
  // 1) класс объектов исследования (максимальный / немаксимальный)
  for (ScAddr const & role : {ScAddr(Keynodes::rrel_maximum_studied_object_class),
                              ScAddr(Keynodes::rrel_not_maximum_studied_object_class)})
  {
    auto it = m_context.CreateIterator5(
        ScType::Unknown, ScType::ConstPermPosArc, element, ScType::ConstPermPosArc, role);
    while (it->Next())
      if (IsSubjectDomain(it->Get(0)))
        return true;
  }

  // 2) исследуемое отношение предметной области
  {
    auto it = m_context.CreateIterator5(
        ScType::Unknown, ScType::ConstCommonArc, element, ScType::ConstPermPosArc, Keynodes::rrel_explored_relation);
    while (it->Next())
      if (IsSubjectDomain(it->Get(0)))
        return true;
  }

  // 3) вхождение в раздел, ключевой sc-элемент которого — предметная область
  {
    auto sections = m_context.CreateIterator3(ScType::ConstNodeStructure, ScType::ConstPermPosArc, element);
    while (sections->Next())
    {
      ScAddr const section = sections->Get(0);
      auto keys = m_context.CreateIterator5(
          section, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, Keynodes::rrel_key_sc_element);
      while (keys->Next())
        if (IsSubjectDomain(keys->Get(2)))
          return true;
    }
  }

  return false;
}

// "Висячий" узел: нет исходящих связей, а входящие — только принадлежность классам/разделам
bool KbElementCorrectnessAgent::IsDangling(ScAddr const & element)
{
  if (m_context.CreateIterator3(element, ScType::Unknown, ScType::Unknown)->Next())
    return false;

  auto it = m_context.CreateIterator3(ScType::Unknown, ScType::Unknown, element);
  while (it->Next())
  {
    ScType const connectorType = m_context.GetElementType(it->Get(1));

    if (connectorType.CanExtendTo(ScType::ConstCommonArc))
      return false; // отношение — содержательная связь

    if (connectorType.CanExtendTo(ScType::ConstPermPosArc))
    {
      ScType const srcType = m_context.GetElementType(it->Get(0));
      if (!srcType.CanExtendTo(ScType::ConstNodeClass) && !srcType.CanExtendTo(ScType::ConstNodeStructure))
        return false;
    }
    else
      return false;
  }
  return true;
}

// Пятиэлементная конструкция: элемент →(принадлежность)→ узел-нарушение, дуга помечена ролью.
void KbElementCorrectnessAgent::ReportViolation(
    ScAddr const & element, ScAddr const & violation, ScStructure & report)
{
  ScAddr const arc = m_context.GenerateConnector(ScType::ConstPermPosArc, element, violation);
  ScAddr const roleArc = m_context.GenerateConnector(
      ScType::ConstPermPosArc, Keynodes::rrel_convention_violation, arc);
  report << element << arc << violation << Keynodes::rrel_convention_violation << roleArc;
  m_logger.Debug("Violation for ", m_context.GetElementSystemIdentifier(element));
}

ScResult KbElementCorrectnessAgent::DoProgram(ScAction & action)
{
  // ВХОД: аргумент действия rrel_1 — адрес проверяемого понятия
  auto const & [element] = action.GetArguments<1>();
  if (!m_context.IsElement(element))
  return ScActionInitiatedAgent::DoProgram(action);   // просто OK, не завершаем общее действие

  ScStructure report = m_context.GenerateStructure();
  report << element;

  // Основной идентификатор
  if (!HasLinkRelation(element, Keynodes::nrel_main_idtf))
    ReportViolation(element, Keynodes::concept_missing_main_idtf, report);

  // Принадлежность предметной области
  if (!InSubjectDomain(element))
    ReportViolation(element, Keynodes::concept_missing_subject_domain, report);

  // Висячий узел
  if (IsDangling(element))
    ReportViolation(element, Keynodes::concept_dangling_element, report);

  // Системный идентификатор: наличие и префикс 
  std::string const idtf = m_context.GetElementSystemIdentifier(element);
  if (idtf.empty())
    ReportViolation(element, Keynodes::concept_missing_system_idtf, report);
  else
{
  ScType const t = m_context.GetElementType(element);
  bool const isClass = ScType::ConstNodeClass.CanExtendTo(t)
      || m_context.CheckConnector(Keynodes::sc_node_class, element, ScType::ConstPermPosArc);
  bool const isRole = ScType::ConstNodeRole.CanExtendTo(t)
      || m_context.CheckConnector(Keynodes::sc_node_role_relation, element, ScType::ConstPermPosArc);
  bool const isNonRole = ScType::ConstNodeNonRole.CanExtendTo(t)
      || m_context.CheckConnector(Keynodes::sc_node_non_role_relation, element, ScType::ConstPermPosArc);

  if (isClass)
  {
    // понятие/класс -> префикс concept_
    if (idtf.rfind("concept_", 0) != 0)
      ReportViolation(element, Keynodes::concept_idtf_prefix_mismatch, report);
  }
  else if (isRole)
  {
    // ролевое отношение -> префикс rrel_ и помечает одинарные дуги
    if (idtf.rfind("rrel_", 0) != 0)
      ReportViolation(element, Keynodes::concept_idtf_prefix_mismatch, report);
    // rrel_ стоит у общей дуги (двойной) — неверно
    if (m_context.CreateIterator3(element, ScType::ConstPermPosArc, ScType::ConstCommonArc)->Next())
      ReportViolation(element, Keynodes::concept_idtf_prefix_mismatch, report);
  }
  else if (isNonRole)
  {
    // неролевое отношение -> префикс nrel_ и помечает двойные дуги
    if (idtf.rfind("nrel_", 0) != 0)
      ReportViolation(element, Keynodes::concept_idtf_prefix_mismatch, report);
    // nrel_ стоит у дуги принадлежности (одинарной) — неверно
    if (m_context.CreateIterator3(element, ScType::ConstPermPosArc, ScType::ConstPermPosArc)->Next())
      ReportViolation(element, Keynodes::concept_idtf_prefix_mismatch, report);
  }
}

  ScAddr const resultArc = m_context.GenerateConnector(ScType::ConstCommonArc, action, report);
  m_context.GenerateConnector(ScType::ConstPermPosArc, ScKeynodes::nrel_result, resultArc);
  return ScActionInitiatedAgent::DoProgram(action); // OK без побочных эффектов
}
