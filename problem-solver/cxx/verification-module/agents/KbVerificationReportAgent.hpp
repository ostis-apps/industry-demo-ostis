#pragma once

#include <sc-memory/sc_agent.hpp>
#include <sc-memory/sc_structure.hpp>

#include <vector>

class KbVerificationReportAgent : public ScActionInitiatedAgent
{
public:
  KbVerificationReportAgent();

  ScAddr GetActionClass() const override;
  ScResult DoProgram(ScAction & action) override;

  utils::ScLogger m_logger;  // public — требование ScAgentManager в 0.10.x

private:
  void AddRole(ScAddr const & from, ScAddr const & to, ScAddr const & role, ScStructure & report);
  void AddRemark(ScAddr const & reportNode, ScAddr const & type,
               std::vector<ScAddr> const & elements, ScStructure & report,
               ScAddr const & lang = ScAddr::Empty);
  ScAddr GetSeverity(ScAddr const & type) const;
};
