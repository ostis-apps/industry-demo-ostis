#include "KbVerificationReportAgent.hpp"
#include "keynodes/Keynodes.hpp"
#include "utils/AppendLog.hpp"

#include <sc-memory/sc_addr.hpp>
#include <sc-memory/sc_result.hpp>
#include <sc-memory/sc_structure.hpp>

KbVerificationReportAgent::KbVerificationReportAgent()
{
  m_logger = utils::ScLogger(
      utils::ScLogger::ScLogType::File, "logs/KbVerificationReportAgent.log", utils::ScLogLevel::Debug);
}

ScAddr KbVerificationReportAgent::GetActionClass() const
{
  return Keynodes::action_compose_verification_report;
}

void KbVerificationReportAgent::AddRole(
    ScAddr const & from, ScAddr const & to, ScAddr const & role, ScStructure & report)
{
  ScAddr const arc = m_context.GenerateConnector(ScType::ConstPermPosArc, from, to);
  ScAddr const roleArc = m_context.GenerateConnector(ScType::ConstPermPosArc, role, arc);
  report << from << arc << to << role << roleArc;
}

ScAddr KbVerificationReportAgent::GetSeverity(ScAddr const & type) const
{
  if (type == ScAddr(Keynodes::concept_dangling_element)
      || type == ScAddr(Keynodes::concept_missing_subject_domain)
      || type == ScAddr(Keynodes::concept_missing_explanation)
      || type == ScAddr(Keynodes::concept_untranslated)
      || type == ScAddr(Keynodes::concept_language_mismatch)
      || type == ScAddr(Keynodes::concept_missing_explanation_in_language))
    return Keynodes::concept_severity_warning;
  return Keynodes::concept_severity_error;
}

void KbVerificationReportAgent::AddRemark(
  ScAddr const & reportNode, ScAddr const & type,
  std::vector<ScAddr> const & elements, ScStructure & report,
  ScAddr const & lang)
{
  ScAddr const remark = m_context.GenerateNode(ScType::ConstNode);

  // отчёт -> замечание (без роли)
  ScAddr const listArc = m_context.GenerateConnector(ScType::ConstPermPosArc, reportNode, remark);
  report << reportNode << listArc << remark;

  // атрибуты входят В замечание (без ролей)
  ScAddr const typeArc = m_context.GenerateConnector(ScType::ConstPermPosArc, type, remark);
  report << type << typeArc << remark;

  ScAddr const sev = GetSeverity(type);
  ScAddr const sevArc = m_context.GenerateConnector(ScType::ConstPermPosArc, sev, remark);
  report << sev << sevArc << remark;

  if (lang.IsValid())
  {
    ScAddr const langArc = m_context.GenerateConnector(ScType::ConstPermPosArc, lang, remark);
    report << lang << langArc << remark;
  }

  // исходящие — к проверяемым элементам (без ролей, без 1'/2')
  for (ScAddr const & el : elements)
  {
    if (!el.IsValid()) continue;
    ScAddr const elArc = m_context.GenerateConnector(ScType::ConstPermPosArc, remark, el);
    report << remark << elArc << el;
  }
}

ScResult KbVerificationReportAgent::DoProgram(ScAction & action)
{
  auto const & [fragment, summary] = action.GetArguments<2>();
  if (!m_context.IsElement(summary))
    return ScActionInitiatedAgent::DoProgram(action);

  ScStructure report = m_context.GenerateStructure();

  // Конструкция 1: класс «сводный отчет верификации» -> узел отчёта
  ScAddr const reportNode = m_context.GenerateNode(ScType::ConstNode);
  ScAddr const classArc = m_context.GenerateConnector(
      ScType::ConstPermPosArc, Keynodes::concept_verification_report, reportNode);
  report << Keynodes::concept_verification_report << classArc << reportNode;
  if (m_context.IsElement(fragment))
  {
    ScAddr const fragArc = m_context.GenerateConnector(ScType::ConstPermPosArc, reportNode, fragment);
    report << reportNode << fragArc << fragment;
  }
  ScAddrUnorderedSet seen;
  size_t count = 0, nStruct = 0, nLogic = 0, nComp = 0;

  auto results = m_context.CreateIterator3(summary, ScType::ConstPermPosArc, ScType::Unknown);
  while (results->Next())
  {
    ScAddr const res = results->Get(2);
    auto members = m_context.CreateIterator3(res, ScType::ConstPermPosArc, ScType::Unknown);
    while (members->Next())
    {
      ScAddr const m = members->Get(2);
      if (!seen.insert(m).second)
        continue;

      // рассматриваем только дуги, помеченные ролями замечаний
      if (!m_context.GetElementType(m).IsConnector())
        continue;

      // A) структура: класс нарушения -> замечание (роль rrel_convention_violation)
      if (m_context.CheckConnector(Keynodes::rrel_convention_violation, m, ScType::ConstPermPosArc))
      {
        ScAddr const type = m_context.GetArcSourceElement(m);        // класс нарушения
        ScAddr const remarkNode = m_context.GetArcTargetElement(m);  // узел замечания
        auto eIt = m_context.CreateIterator3(remarkNode, ScType::ConstPermPosArc, ScType::Unknown);
        if (eIt->Next())                                             // единственная исходящая -> элемент
        {
          AddRemark(reportNode, type, {eIt->Get(2)}, report);
          ++count; ++nStruct;
        }
        continue;
      }

      // C) полнота: gap -> элемент (роль rrel_missing_translation); тип и язык — входящие в gap
      if (m_context.CheckConnector(Keynodes::rrel_missing_translation, m, ScType::ConstPermPosArc))
      {
        ScAddr const gap = m_context.GetArcSourceElement(m);
        ScAddr const el  = m_context.GetArcTargetElement(m);
        auto tIt = m_context.CreateIterator5(ScType::Unknown, ScType::ConstPermPosArc, gap,
            ScType::ConstPermPosArc, Keynodes::rrel_gap_type);
        if (tIt->Next())
        {
          ScAddr const type = tIt->Get(0);
          auto lIt = m_context.CreateIterator5(ScType::Unknown, ScType::ConstPermPosArc, gap,
              ScType::ConstPermPosArc, Keynodes::rrel_gap_language);
          ScAddr const lang = lIt->Next() ? lIt->Get(0) : ScAddr::Empty;
          AddRemark(reportNode, type, {el}, report, lang);
          utils::AppendLog("logs/KbVerificationReportAgent.log",
              "completeness remark: element=" + m_context.GetElementSystemIdentifier(el) +
              " type=" + m_context.GetElementSystemIdentifier(type) +
              " lang=" + (lang.IsValid() ? m_context.GetElementSystemIdentifier(lang) : std::string("-")));
          ++count; ++nComp;
        }
        continue;
      }

      // B) логика: вид -> c (роль rrel_contradiction_kind); участники c -> 1'/2'
      if (m_context.CheckConnector(Keynodes::rrel_contradiction_kind, m, ScType::ConstPermPosArc))
      {
        ScAddr const kind = m_context.GetArcSourceElement(m);
        ScAddr const c    = m_context.GetArcTargetElement(m);
        std::vector<ScAddr> parts;
        auto p1 = m_context.CreateIterator5(c, ScType::ConstPermPosArc, ScType::Unknown,
            ScType::ConstPermPosArc, ScKeynodes::rrel_1);
        if (p1->Next()) parts.push_back(p1->Get(2));
        auto p2 = m_context.CreateIterator5(c, ScType::ConstPermPosArc, ScType::Unknown,
            ScType::ConstPermPosArc, ScKeynodes::rrel_2);
        if (p2->Next()) parts.push_back(p2->Get(2));
        AddRemark(reportNode, kind, parts, report);
        ++count; ++nLogic;
        continue;
      }
    }
  }
  m_logger.Info("Report built: total=", count, " structure=", nStruct, " logic=", nLogic, " completeness=", nComp);
  m_logger.Info("Verification report built, remarks=", count);

  ScAddr const resultArc = m_context.GenerateConnector(ScType::ConstCommonArc, action, report);
  m_context.GenerateConnector(ScType::ConstPermPosArc, ScKeynodes::nrel_result, resultArc);
  return ScActionInitiatedAgent::DoProgram(action);
}
