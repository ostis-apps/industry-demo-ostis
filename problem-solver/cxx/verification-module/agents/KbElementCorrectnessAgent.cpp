#include "KbElementCorrectnessAgent.hpp"
#include "keynodes/Keynodes.hpp"
#include "utils/AppendLog.hpp"

#include <string>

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
  auto const name = [this](ScAddr const & a) -> std::string {
    std::string const idtf = m_context.GetElementSystemIdentifier(a);
    return idtf.empty() ? ("#" + std::to_string(a.Hash())) : idtf;
  };
  // дуги, создаваемые самой верификацией
  auto const isServiceArc = [this](ScAddr const & arc) {
    return m_context.CheckConnector(ScKeynodes::rrel_1, arc, ScType::ConstPermPosArc)
        || m_context.CheckConnector(ScKeynodes::rrel_2, arc, ScType::ConstPermPosArc)
        || m_context.CheckConnector(Keynodes::rrel_missing_translation, arc, ScType::ConstPermPosArc)
        || m_context.CheckConnector(Keynodes::rrel_convention_violation, arc, ScType::ConstPermPosArc);
  };
  // служебный источник: классификация или узел замечания/пробела/противоречия
  auto const isServiceSource = [this](ScAddr const & src) {
    ScType const t = m_context.GetElementType(src);
    if (t.CanExtendTo(ScType::ConstNodeClass) || t.CanExtendTo(ScType::ConstNodeStructure)
        || t.CanExtendTo(ScType::ConstNodeRole) || t.CanExtendTo(ScType::ConstNodeNonRole))
      return true;
    if (m_context.CheckConnector(Keynodes::concept_translation_gap, src, ScType::ConstPermPosArc)) return true;
    if (m_context.CheckConnector(Keynodes::concept_contradiction, src, ScType::ConstPermPosArc)) return true;
    return m_context.CreateIterator5(ScType::Unknown, ScType::ConstPermPosArc, src,
        ScType::ConstPermPosArc, Keynodes::rrel_convention_violation)->Next();
  };
  // связка системного идентификатора
  auto const isSysIdtf = [this](ScAddr const & arc) {
    return m_context.CheckConnector(ScKeynodes::nrel_system_identifier, arc, ScType::ConstPermPosArc);
  };

  // исходящие: всё содержательное, кроме служебных и системного idtf
  auto out = m_context.CreateIterator3(element, ScType::Unknown, ScType::Unknown);
  while (out->Next())
  {
    ScAddr const arc = out->Get(1);
    ScAddr const tgt = out->Get(2);
    if (isServiceArc(arc) || isSysIdtf(arc)) continue;
    if (m_context.GetElementType(arc).CanExtendTo(ScType::ConstPermPosArc)
        && m_context.GetElementType(tgt).IsConnector() && isSysIdtf(tgt))
      continue;  // членство в связке системного idtf
    utils::AppendLog("logs/KbElementCorrectnessAgent.log",
        "IsDangling " + name(element) + " = false (outgoing to " + name(tgt) + ")\n");
    return false;
  }

  // входящие: всё содержательное, кроме классификации и служебных
  auto in = m_context.CreateIterator3(ScType::Unknown, ScType::Unknown, element);
  while (in->Next())
  {
    ScAddr const arc = in->Get(1);
    if (isServiceArc(arc)) continue;
    if (m_context.GetElementType(arc).CanExtendTo(ScType::ConstPermPosArc) && isServiceSource(in->Get(0)))
      continue;
    utils::AppendLog("logs/KbElementCorrectnessAgent.log",
        "IsDangling " + name(element) + " = false (incoming from " + name(in->Get(0)) + ")\n");
    return false;
  }

  utils::AppendLog("logs/KbElementCorrectnessAgent.log", "IsDangling " + name(element) + " = true\n");
  return true;
}

// Пятиэлементная конструкция: элемент →(принадлежность)→ узел-нарушение, дуга помечена ролью.
// Замечание об оформлении: узел-замечание remark.
// Все дуги входят В remark (класс нарушения -> remark),
// кроме дуги к проверяемому элементу (remark -> element).
void KbElementCorrectnessAgent::ReportViolation(
  ScAddr const & element, ScAddr const & violation, ScStructure & report)
{
  ScAddr const remark = m_context.GenerateNode(ScType::ConstNode);

  // remark -> проверяемый элемент: единственная исходящая дуга замечания
  ScAddr const elementArc = m_context.GenerateConnector(ScType::ConstPermPosArc, remark, element);

  // класс нарушения -> remark: входящая дуга, помечена ролью
  ScAddr const typeArc = m_context.GenerateConnector(ScType::ConstPermPosArc, violation, remark);
  ScAddr const typeRoleArc = m_context.GenerateConnector(
    ScType::ConstPermPosArc, Keynodes::rrel_convention_violation, typeArc);

  report << remark << elementArc << element
         << typeArc << violation << Keynodes::rrel_convention_violation << typeRoleArc;

  m_logger.Debug("Violation for ", m_context.GetElementSystemIdentifier(element));
}

ScResult KbElementCorrectnessAgent::DoProgram(ScAction & action)
{
  // ВХОД: аргумент действия rrel_1 — адрес проверяемого понятия
  auto const & [element] = action.GetArguments<1>();
  if (!m_context.IsElement(element))
  return ScActionInitiatedAgent::DoProgram(action);   // просто OK, не завершаем общее действие
  
  bool dangling_check = IsDangling(element);

  ScStructure report = m_context.GenerateStructure();
  report << element;
  
  // Висячий узел
  if (dangling_check)
    ReportViolation(element, Keynodes::concept_dangling_element, report);

  // Основной идентификатор
  if (!HasLinkRelation(element, Keynodes::nrel_main_idtf))
    ReportViolation(element, Keynodes::concept_missing_main_idtf, report);

  // Принадлежность предметной области
  if (!InSubjectDomain(element))
    ReportViolation(element, Keynodes::concept_missing_subject_domain, report);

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
