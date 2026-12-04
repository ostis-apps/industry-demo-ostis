#pragma once

#include <sc-memory/sc_agent.hpp>
#include <sc-memory/sc_structure.hpp>

#include <string>
#include <vector>

class KbCompletenessAgent : public ScActionInitiatedAgent
{
public:
  KbCompletenessAgent();

  ScAddr GetActionClass() const override;
  ScResult DoProgram(ScAction & action) override; 

private:

  std::vector<ScAddr> GetRequiredLanguages() const;
  ScAddr FindLabel(ScAddr const & link, std::vector<ScAddr> const & langs) const;
  ScAddr GetLinkLanguage(ScAddr const & link, std::vector<ScAddr> const & langs) const;

  void CheckIdtfCompleteness(ScAddr const & element, std::vector<ScAddr> const & langs, ScStructure & report);
  void CheckOptionalText(
      ScAddr const & element,
      ScAddr const & directRelation,
      ScAddr const & docClass,
      ScAddr const & gapType,
      std::vector<ScAddr> const & langs,
      ScStructure & report);
  void CheckLabelContent(
      ScAddr const & element, ScAddr const & label, std::string const & content, ScStructure & report);
  void ReportGap(ScAddr const & element, ScAddr const & gapType, ScAddr const & lang, ScStructure & report);
};
