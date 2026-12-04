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

// Конструкции 2-4 спецификации: замечание + тип + серьёзность + элемент(ы).
void KbVerificationReportAgent::AddRemark(
    ScAddr const & reportNode, ScAddr const & type,
    std::vector<ScAddr> const & elements, ScStructure & report,
    ScAddr const & lang)
{
  ScAddr const remark = m_context.GenerateNode(ScType::ConstNode);
  AddRole(reportNode, remark, Keynodes::rrel_remark, report);
  AddRole(remark, type, Keynodes::rrel_remark_type, report);
  AddRole(remark, GetSeverity(type), Keynodes::rrel_severity, report);
  for (ScAddr const & el : elements)
    if (el.IsValid())
      AddRole(remark, el, Keynodes::rrel_remark_element, report);
  if (lang.IsValid())
    AddRole(remark, lang, Keynodes::rrel_remark_language, report);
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
    AddRole(reportNode, fragment, Keynodes::rrel_report_fragment, report);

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

      // A) структура: element -> violation, роль rrel_convention_violation
      if (m_context.CheckConnector(Keynodes::rrel_convention_violation, m, ScType::ConstPermPosArc))
      {
        AddRemark(reportNode, m_context.GetArcTargetElement(m),
                  {m_context.GetArcSourceElement(m)}, report);
        ++count; ++nStruct;
        continue;
      }

      // C) полнота: element -> gap, роль rrel_missing_translation; тип берём у gap по rrel_gap_type
      if (m_context.CheckConnector(Keynodes::rrel_missing_translation, m, ScType::ConstPermPosArc))
      {
        ScAddr const el  = m_context.GetArcSourceElement(m);
        ScAddr const gap = m_context.GetArcTargetElement(m);
        auto tIt = m_context.CreateIterator5(
            gap, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, Keynodes::rrel_gap_type);
          if (tIt->Next())
          {
          auto langIt = m_context.CreateIterator5(
              gap, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, Keynodes::rrel_gap_language);
          ScAddr const lang = langIt->Next() ? langIt->Get(2) : ScAddr::Empty;
          AddRemark(reportNode, tIt->Get(2), {el}, report, lang);
          utils::AppendLog("logs/KbVerificationReportAgent.log",
              "completeness remark: element=" + m_context.GetElementSystemIdentifier(el) +
              " type=" + m_context.GetElementSystemIdentifier(tIt->Get(2)) +
              " lang=" + (lang.IsValid() ? m_context.GetElementSystemIdentifier(lang) : std::string("-")));
          ++count; ++nComp;
          }
        continue;
      }

      // B) логика: c -> kind, роль rrel_contradiction_kind; участники по rrel_participant
      if (m_context.CheckConnector(Keynodes::rrel_contradiction_kind, m, ScType::ConstPermPosArc))
      {
        ScAddr const c    = m_context.GetArcSourceElement(m);
        ScAddr const kind = m_context.GetArcTargetElement(m);
        std::vector<ScAddr> parts;
        auto pIt = m_context.CreateIterator5(
            c, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, Keynodes::rrel_participant);
        while (pIt->Next())
          parts.push_back(pIt->Get(2));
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
