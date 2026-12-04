#include "KbCompletenessAgent.hpp"
#include "keynodes/Keynodes.hpp"
#include "utils/AppendLog.hpp"

#include <sc-memory/sc_addr.hpp>
#include <sc-memory/sc_result.hpp>
#include <sc-memory/sc_structure.hpp>

KbCompletenessAgent::KbCompletenessAgent()
{
  m_logger = utils::ScLogger(
      utils::ScLogger::ScLogType::File, "logs/KbCompletenessAgent.log", utils::ScLogLevel::Debug);
}

ScAddr KbCompletenessAgent::GetActionClass() const
{
  return Keynodes::action_evaluate_kb_element_correctness;
}

// ---------- мелкие помощники ----------

static std::string Trim(std::string const & s)
{
  size_t const begin = s.find_first_not_of(" \t\n\r");
  if (begin == std::string::npos)
    return "";
  size_t const end = s.find_last_not_of(" \t\n\r");
  return s.substr(begin, end - begin + 1);
}

static bool HasCyrillic(std::string const & s)
{
  for (unsigned char c : s)
    if (c == 0xD0 || c == 0xD1)  // первые байты кириллицы в UTF-8
      return true;
  return false;
}

static bool HasLatin(std::string const & s)
{
  for (char c : s)
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
      return true;
  return false;
}

std::vector<ScAddr> KbCompletenessAgent::GetRequiredLanguages() const
{
  std::vector<ScAddr> langs;
  auto it = m_context.CreateIterator3(Keynodes::required_languages, ScType::ConstPermPosArc, ScType::Unknown);
  while (it->Next())
    langs.push_back(it->Get(2));

  if (langs.empty())  // множество в БЗ не задано — фолбэк
  {
    langs.push_back(ScAddr(Keynodes::lang_ru));
    langs.push_back(ScAddr(Keynodes::lang_en));
  }
  return langs;
}

ScAddr KbCompletenessAgent::FindLabel(ScAddr const & link, std::vector<ScAddr> const & langs) const
{
  for (ScAddr const & l : langs)
    if (m_context.CheckConnector(l, link, ScType::ConstPermPosArc))
      return l;
  return ScAddr::Empty;
}

ScAddr KbCompletenessAgent::GetLinkLanguage(ScAddr const & link, std::vector<ScAddr> const & langs) const
{
  ScAddr const label = FindLabel(link, langs);
  if (label.IsValid())
    return label;

  // метки нет — определяем по содержимому (по спецификации)
  std::string content;
  if (!m_context.GetLinkContent(link, content) || Trim(content).empty())
    return ScAddr::Empty;
  return HasCyrillic(content) ? ScAddr(Keynodes::lang_ru) : ScAddr(Keynodes::lang_en);
}

// Конструкции из спецификации:
//  элемент -> пробел (роль «пробел'»), элемент -> язык (роль «язык пробела'»),
//  пробел -> тип (роль «тип пробела'» — маленькое расширение, нужно отчётному агенту),
//  пробел ∈ «пробел перевода» (на этот класс потом сможет реагировать translation_fill).
void KbCompletenessAgent::ReportGap(
    ScAddr const & element, ScAddr const & gapType, ScAddr const & lang, ScStructure & report)
{
  ScAddr const gap = m_context.GenerateNode(ScType::ConstNode);

  ScAddr const gapArc = m_context.GenerateConnector(ScType::ConstPermPosArc, element, gap);
  ScAddr const gapRoleArc = m_context.GenerateConnector(
    ScType::ConstPermPosArc, Keynodes::rrel_missing_translation, gapArc);
report << element << gapArc << gap << Keynodes::rrel_missing_translation << gapRoleArc;

  if (lang.IsValid())
  {
    ScAddr const gapLangArc = m_context.GenerateConnector(ScType::ConstPermPosArc, gap, lang);
ScAddr const gapLangRoleArc =
    m_context.GenerateConnector(ScType::ConstPermPosArc, Keynodes::rrel_gap_language, gapLangArc);
    report << gap << gapLangArc << lang << Keynodes::rrel_gap_language << gapLangRoleArc;
  }

  ScAddr const typeArc = m_context.GenerateConnector(ScType::ConstPermPosArc, gap, gapType);
  ScAddr const typeRoleArc = m_context.GenerateConnector(ScType::ConstPermPosArc, Keynodes::rrel_gap_type, typeArc);
  report << gap << typeArc << gapType << Keynodes::rrel_gap_type << typeRoleArc;

  ScAddr const classArc =
      m_context.GenerateConnector(ScType::ConstPermPosArc, Keynodes::concept_translation_gap, gap);
  report << Keynodes::concept_translation_gap << classArc << gap;

  m_logger.Debug("Gap for ", m_context.GetElementSystemIdentifier(element));
  utils::AppendLog("logs/KbCompletenessAgent_full.log",
    "Gap for " + m_context.GetElementSystemIdentifier(element));
}

// Метка есть, но содержимое ей противоречит
void KbCompletenessAgent::CheckLabelContent(
    ScAddr const & element, ScAddr const & label, std::string const & content, ScStructure & report)
{
  bool const cyr = HasCyrillic(content);
  bool const lat = HasLatin(content);
  if (!cyr && !lat)
    return;  // числа/символы без букв — не проверяем

  bool mismatch = false;
  if (label == ScAddr(Keynodes::lang_ru))
    mismatch = !cyr;  // помечено русским, а кириллицы нет
  else if (label == ScAddr(Keynodes::lang_en))
    mismatch = cyr;   // помечено английским, а внутри кириллица

  if (mismatch)
    ReportGap(element, Keynodes::concept_language_mismatch, label, report);
}

// 1) основной идентификатор: обязателен на всех языках + качество текстов
void KbCompletenessAgent::CheckIdtfCompleteness(
    ScAddr const & element, std::vector<ScAddr> const & langs, ScStructure & report)
{
  struct IdtfInfo
  {
    ScAddr lang;
    std::string content;
  };
  std::vector<IdtfInfo> idtfs;
  ScAddrUnorderedSet present;

  auto it = m_context.CreateIterator5(
      element, ScType::ConstCommonArc, ScType::ConstNodeLink, ScType::ConstPermPosArc, Keynodes::nrel_main_idtf);
  while (it->Next())
  {
    ScAddr const link = it->Get(2);
    std::string content;
    m_context.GetLinkContent(link, content);
    std::string const trimmed = Trim(content);

    if (trimmed.empty())
    {
      ReportGap(element, Keynodes::concept_empty_text, FindLabel(link, langs), report);
      continue;
    }

    ScAddr const lang = GetLinkLanguage(link, langs);
    if (!lang.IsValid())
      continue;

    ScAddr const label = FindLabel(link, langs);
    if (label.IsValid())
      CheckLabelContent(element, label, trimmed, report);

    idtfs.push_back({lang, trimmed});
    present.insert(lang);
  }

  for (ScAddr const & req : langs)
    if (!present.count(req))
      ReportGap(element, Keynodes::concept_missing_idtf_in_language, req, report);

  // «перевод» дословно совпадает с оригиналом
  for (size_t i = 0; i < idtfs.size(); ++i)
    for (size_t j = i + 1; j < idtfs.size(); ++j)
      if (idtfs[i].lang != idtfs[j].lang && idtfs[i].content == idtfs[j].content)
        ReportGap(element, Keynodes::concept_untranslated, idtfs[j].lang, report);
}

// 2) определение/пояснение: если есть хотя бы на одном языке — должны быть на всех.
// Проверяем обе формы: прямую (=> отношение: ссылка) и форму БЗ ISA-88/IMS
// (element <- rrel_key_sc_element: doc(∈ класс) <= nrel_sc_text_translation: перевод -> rrel_example: ссылка)
void KbCompletenessAgent::CheckOptionalText(
    ScAddr const & element,
    ScAddr const & directRelation,
    ScAddr const & docClass,
    ScAddr const & gapType,
    std::vector<ScAddr> const & langs,
    ScStructure & report)
{
  ScAddrUnorderedSet present;

  auto direct = m_context.CreateIterator5(
      element, ScType::ConstCommonArc, ScType::ConstNodeLink, ScType::ConstPermPosArc, directRelation);
  while (direct->Next())
  {
    ScAddr const lang = GetLinkLanguage(direct->Get(2), langs);
    if (lang.IsValid())
      present.insert(lang);
  }

  auto docs = m_context.CreateIterator5(
      ScType::Unknown, ScType::ConstPermPosArc, element, ScType::ConstPermPosArc, ScKeynodes::rrel_key_sc_element);
  while (docs->Next())
  {
    ScAddr const doc = docs->Get(0);
    if (!m_context.CheckConnector(docClass, doc, ScType::ConstPermPosArc))
      continue;

    auto translations = m_context.CreateIterator5(
        ScType::Unknown, ScType::ConstCommonArc, doc, ScType::ConstPermPosArc, Keynodes::nrel_sc_text_translation);
    while (translations->Next())
    {
      auto examples = m_context.CreateIterator5(
          translations->Get(0), ScType::ConstPermPosArc, ScType::ConstNodeLink, ScType::ConstPermPosArc,
          Keynodes::rrel_example);
      while (examples->Next())
      {
        ScAddr const lang = GetLinkLanguage(examples->Get(2), langs);
        if (lang.IsValid())
          present.insert(lang);
      }
    }
  }

  if (present.empty())
    return;  // текста нет вообще — по нашим правилам это не нарушение

  for (ScAddr const & req : langs)
    if (!present.count(req))
      ReportGap(element, gapType, req, report);
}

ScResult KbCompletenessAgent::DoProgram(ScAction & action)
{
  auto const & [element] = action.GetArguments<1>();
  if (!m_context.IsElement(element))
    return ScActionInitiatedAgent::DoProgram(action);
        
          ScType const t = m_context.GetElementType(element);
  bool const isConcept = ScType::ConstNodeClass.CanExtendTo(t)
      || m_context.CheckConnector(Keynodes::sc_node_class, element, ScType::ConstPermPosArc);
  bool const isRelation = ScType::ConstNodeRole.CanExtendTo(t)
      || ScType::ConstNodeNonRole.CanExtendTo(t)
      || m_context.CheckConnector(Keynodes::sc_node_role_relation, element, ScType::ConstPermPosArc)
      || m_context.CheckConnector(Keynodes::sc_node_non_role_relation, element, ScType::ConstPermPosArc);

  m_logger.Debug("completeness: element=", m_context.GetElementSystemIdentifier(element),
                 " isConcept=", isConcept, " isRelation=", isRelation);
  utils::AppendLog("logs/KbCompletenessAgent_full.log",
    "completeness: element=" + m_context.GetElementSystemIdentifier(element)
+ " isConcept=" + (isConcept ? "true" : "false")
+ " isRelation=" + (isRelation ? "true" : "false")
);

  if (!isConcept && !isRelation)
    return ScActionInitiatedAgent::DoProgram(action);
        

  m_logger.Debug("completeness: element=", m_context.GetElementSystemIdentifier(element),
                 " isConcept=", isConcept, " isRelation=", isRelation);

  if (!isConcept && !isRelation)
    return ScActionInitiatedAgent::DoProgram(action);

  ScStructure report = m_context.GenerateStructure();
  report << element;

  std::vector<ScAddr> const langs = GetRequiredLanguages();

  CheckIdtfCompleteness(element, langs, report);

  if (isConcept)
  {
    CheckOptionalText(element, Keynodes::nrel_definition, Keynodes::definition,
                  Keynodes::concept_missing_definition_in_language, langs, report);
CheckOptionalText(element, Keynodes::nrel_explanation, Keynodes::explanation,
                  Keynodes::concept_missing_explanation_in_language, langs, report);
  }

  ScAddr const resultArc = m_context.GenerateConnector(ScType::ConstCommonArc, action, report);
  m_context.GenerateConnector(ScType::ConstPermPosArc, ScKeynodes::nrel_result, resultArc);
  return ScActionInitiatedAgent::DoProgram(action);
}
