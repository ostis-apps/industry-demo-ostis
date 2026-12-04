#pragma once

#include <sc-memory/sc_agent.hpp>

class KbElementCorrectnessAgent : public ScActionInitiatedAgent
{
public:
  KbElementCorrectnessAgent(); 
  ScAddr GetActionClass() const override;      // на какой класс действия откликаюсь
  ScResult DoProgram(ScAction & action) override;  // что делаю

private:
  bool HasLinkRelation(ScAddr const & element, ScAddr const & relation);
  bool IsSubjectDomain(ScAddr const & node);
  bool InSubjectDomain(ScAddr const & element);
  bool IsDangling(ScAddr const & element);
  void ReportViolation(ScAddr const & element, ScAddr const & violationClass, ScStructure & report);
};
