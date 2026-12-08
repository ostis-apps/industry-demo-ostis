#include "KbLogicCheckAgent.hpp"
#include "keynodes/Keynodes.hpp"

#include <sc-memory/sc_addr.hpp>
#include <sc-memory/sc_result.hpp>
#include <sc-memory/sc_structure.hpp>

KbLogicCheckAgent::KbLogicCheckAgent()
{
  m_logger = utils::ScLogger(
      utils::ScLogger::ScLogType::File, "logs/KbLogicCheckAgent.log", utils::ScLogLevel::Debug);
}

ScAddr KbLogicCheckAgent::GetActionClass() const
{
  return Keynodes::action_evaluate_kb_element_correctness;
}

// Нормализация идентификатора: trim, схлопывание пробелов, нижний регистр (латиница+кириллица), ё->е.
std::string KbLogicCheckAgent::NormalizeIdtf(std::string const & input)
{
  std::string out;
  out.reserve(input.size());
  bool lastSpace = true;
  size_t i = 0;
  while (i < input.size())
  {
    unsigned char c = input[i];
    uint32_t cp = 0;
    size_t len = 0;
    if (c < 0x80) { cp = c; len = 1; }
    else if ((c >> 5) == 0x6) { cp = c & 0x1F; len = 2; }
    else if ((c >> 4) == 0xE) { cp = c & 0x0F; len = 3; }
    else if ((c >> 3) == 0x1E) { cp = c & 0x07; len = 4; }
    else { ++i; continue; }
    if (i + len > input.size()) break;
    for (size_t k = 1; k < len; ++k) cp = (cp << 6) | (input[i + k] & 0x3F);
    i += len;

    if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0xA0)
    {
      if (!lastSpace) { out += ' '; lastSpace = true; }
      continue;
    }
    lastSpace = false;

    if (cp >= 'A' && cp <= 'Z') cp += 32;
    else if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;
    else if (cp == 0x0401 || cp == 0x0451) cp = 0x0435;

    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000)
    {
      out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    }
    else
    {
      out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F));
      out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    }
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

ScAddr KbLogicCheckAgent::GetLinkLanguage(ScAddr const & link)
{
  if (m_context.CheckConnector(Keynodes::lang_ru, link, ScType::ConstPermPosArc)) return Keynodes::lang_ru;
  if (m_context.CheckConnector(Keynodes::lang_en, link, ScType::ConstPermPosArc)) return Keynodes::lang_en;
  std::string content;
  if (m_context.GetLinkContent(link, content))
  {
    for (unsigned char ch : content)
      if (ch == 0xD0 || ch == 0xD1) return Keynodes::lang_ru; // кириллица в UTF-8
    return Keynodes::lang_en;
  }
  return ScAddr::Empty;
}

// Есть ли уже противоречие данного вида с участниками a и b (чтобы не плодить дубли).
bool KbLogicCheckAgent::ContradictionExists(ScAddr const & kind, ScAddr const & a, ScAddr const & b)
{
  auto it = m_context.CreateIterator3(Keynodes::concept_contradiction, ScType::ConstPermPosArc, ScType::ConstNode);
  while (it->Next())
  {
    ScAddr const c = it->Get(2);
    // вид -> c
    if (!m_context.CreateIterator5(kind, ScType::ConstPermPosArc, c,
          ScType::ConstPermPosArc, Keynodes::rrel_contradiction_kind)->Next())
      continue;
    // исходящие дуги c — только участники; порядок не важен
    bool hasA = false, hasB = false;
    auto pIt = m_context.CreateIterator3(c, ScType::ConstPermPosArc, ScType::Unknown);
    while (pIt->Next())
    {
      ScAddr const p = pIt->Get(2);
      if (p == a) hasA = true;
      if (p == b) hasB = true;
    }
    if (hasA && hasB) return true;
  }
  return false;
}

void KbLogicCheckAgent::ReportContradiction(
  ScAddr const & kind, std::vector<ScAddr> const & participants, ScStructure & report)
{
  ScAddr const c = m_context.GenerateNode(ScType::ConstNode);
  ScAddr const classArc = m_context.GenerateConnector(ScType::ConstPermPosArc, Keynodes::concept_contradiction, c);
  report << Keynodes::concept_contradiction << classArc << c;   // классификация — без изменений

  // вид противоречия -> c (входящая), роль rrel_contradiction_kind
  ScAddr const kindArc = m_context.GenerateConnector(ScType::ConstPermPosArc, kind, c);
  ScAddr const kindRole = m_context.GenerateConnector(ScType::ConstPermPosArc, Keynodes::rrel_contradiction_kind, kindArc);
  report << kindArc << kind << Keynodes::rrel_contradiction_kind << kindRole;

  // c -> 1': a, c -> 2': b (исходящие к проверяемым элементам)
  for (size_t i = 0; i < participants.size(); ++i)
  {
    ScAddr const pArc = m_context.GenerateConnector(ScType::ConstPermPosArc, c, participants[i]);
    ScAddr const role = (i == 0) ? ScAddr(ScKeynodes::rrel_1) : ScAddr(ScKeynodes::rrel_2);
    ScAddr const pRole = m_context.GenerateConnector(ScType::ConstPermPosArc, role, pArc);
    report << pArc << participants[i] << role << pRole;
  }
  m_logger.Debug("Contradiction reported for ", m_context.GetElementSystemIdentifier(c));
}

void KbLogicCheckAgent::CheckDuplicates(ScAddr const & element, ScStructure & report)
{
  std::vector<std::pair<std::string, ScAddr>> own;
  auto ownIt = m_context.CreateIterator5(
      element, ScType::ConstCommonArc, ScType::ConstNodeLink, ScType::ConstPermPosArc, Keynodes::nrel_main_idtf);
  while (ownIt->Next())
  {
    std::string content;
    if (m_context.GetLinkContent(ownIt->Get(2), content))
      own.emplace_back(NormalizeIdtf(content), GetLinkLanguage(ownIt->Get(2)));
  }
  if (own.empty()) return;

  auto all = m_context.CreateIterator5(
      ScType::Unknown, ScType::ConstCommonArc, ScType::ConstNodeLink, ScType::ConstPermPosArc, Keynodes::nrel_main_idtf);
  while (all->Next())
  {
    ScAddr const other = all->Get(0);
    if (other == element) continue;
    std::string content;
    if (!m_context.GetLinkContent(all->Get(2), content)) continue;
    std::string const norm = NormalizeIdtf(content);
    ScAddr const lang = GetLinkLanguage(all->Get(2));

    for (auto const & [n, l] : own)
    {
      if (n != norm) continue;
      if (l.IsValid() && lang.IsValid() && l != lang) continue; // разные языки — не дубль
      if (!ContradictionExists(Keynodes::concept_duplicate_concepts, element, other))
        ReportContradiction(Keynodes::concept_duplicate_concepts, {element, other}, report);
      break;
    }
  }
}

void KbLogicCheckAgent::CheckDomains(ScAddr const & element, ScStructure & report)
{
  auto domains = m_context.CreateIterator5(
      element, ScType::ConstCommonArc, ScType::Unknown, ScType::ConstPermPosArc, Keynodes::nrel_domain);
  while (domains->Next())
  {
    ScAddr const domainClass = domains->Get(2);

    // класс + все транзитивные подклассы по включение*
    ScAddrUnorderedSet classes;
    std::vector<ScAddr> stack{domainClass};
    while (!stack.empty())
    {
      ScAddr const c = stack.back();
      stack.pop_back();
      if (!classes.insert(c).second) continue;
      auto sub = m_context.CreateIterator5(c, ScType::ConstCommonArc, ScType::Unknown, ScType::ConstPermPosArc, Keynodes::nrel_inclusion);
      while (sub->Next()) stack.push_back(sub->Get(2));
    }

    // связки отношения: element ->(принадлежность)-> общая дуга; первый компонент = источник дуги
    auto arcs = m_context.CreateIterator3(element, ScType::ConstPermPosArc, ScType::ConstCommonArc);
    while (arcs->Next())
    {
      ScAddr const first = m_context.GetArcSourceElement(arcs->Get(2));
      if (first == element) continue;
      bool ok = false;
      for (ScAddr const & c : classes)
        if (m_context.CheckConnector(c, first, ScType::ConstPermPosArc)) { ok = true; break; }
      if (!ok && !ContradictionExists(Keynodes::concept_relation_domain_violation, element, first))
        ReportContradiction(Keynodes::concept_relation_domain_violation, {element, first}, report);
    }
  }
}

ScResult KbLogicCheckAgent::DoProgram(ScAction & action)
{
  auto const & [element] = action.GetArguments<1>();
  if (!m_context.IsElement(element))
  return ScActionInitiatedAgent::DoProgram(action);   // просто OK, не завершаем общее действие

  ScStructure report = m_context.GenerateStructure();
  report << element;

  CheckDuplicates(element, report);
  CheckDomains(element, report);

  ScAddr const resultArc = m_context.GenerateConnector(ScType::ConstCommonArc, action, report);
  m_context.GenerateConnector(ScType::ConstPermPosArc, ScKeynodes::nrel_result, resultArc);
  return ScActionInitiatedAgent::DoProgram(action); // OK без побочных эффектов
}
