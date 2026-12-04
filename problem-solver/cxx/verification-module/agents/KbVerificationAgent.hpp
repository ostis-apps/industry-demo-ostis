#pragma once
#include <sc-memory/sc_agent.hpp>
#include <sc-memory/sc_structure.hpp>

class KbVerificationAgent : public ScActionInitiatedAgent
{
public:
  KbVerificationAgent();
  ScAddr GetActionClass() const override;
  ScResult DoProgram(ScAction & action) override;
private:
  size_t CountResults(ScAddr const & a);
  size_t CountMembers(ScAddr const & s);
  void CollectElements(ScAddr const & node, ScAddrUnorderedSet & seen, std::vector<ScAddr> & out);
  bool HasRemarks(ScAddr const & res);
  void WaitResults(ScAddr const & a);
  void AddRole(ScAddr const & from, ScAddr const & to, ScAddr const & role, ScStructure & report);
};
