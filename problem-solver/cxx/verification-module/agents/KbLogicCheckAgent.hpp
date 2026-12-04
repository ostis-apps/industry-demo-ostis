#pragma once

#include <sc-memory/sc_agent.hpp>
#include <sc-memory/sc_structure.hpp>

#include <string>
#include <vector>

class KbLogicCheckAgent : public ScActionInitiatedAgent
{
public:
  KbLogicCheckAgent();
  ScAddr GetActionClass() const override;
  ScResult DoProgram(ScAction & action) override;

private:
  void CheckDuplicates(ScAddr const & element, ScStructure & report);
  void CheckDomains(ScAddr const & element, ScStructure & report);
  void ReportContradiction(ScAddr const & kind, std::vector<ScAddr> const & participants, ScStructure & report);
  bool ContradictionExists(ScAddr const & kind, ScAddr const & a, ScAddr const & b);
  ScAddr GetLinkLanguage(ScAddr const & link);
  static std::string NormalizeIdtf(std::string const & input);
};
