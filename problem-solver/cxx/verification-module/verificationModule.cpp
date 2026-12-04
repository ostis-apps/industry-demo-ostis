#include "verificationModule.hpp"

#include "agents/KbElementCorrectnessAgent.hpp" 
#include "agents/KbLogicCheckAgent.hpp" 
#include "agents/KbVerificationAgent.hpp"
#include "agents/KbCompletenessAgent.hpp"
#include "agents/KbVerificationReportAgent.hpp"

SC_MODULE_REGISTER(VerificationModule)
    ->Agent<KbElementCorrectnessAgent>()
    ->Agent<KbLogicCheckAgent>()
    ->Agent<KbVerificationAgent>()
    ->Agent<KbCompletenessAgent>()
    ->Agent<KbVerificationReportAgent>();
