#include "questionModule.hpp"

#include "AgentForClassificationAnswer.hpp" 
#include "AgentForConceptSearch.hpp" 
#include "AgentForDefinitionAnswer.hpp"
#include "AgentForRelationExplanation.hpp"

SC_MODULE_REGISTER(QuestionModule)
    ->Agent<AgentForClassificationAnswer>()
    ->Agent<AgentForConceptSearch>()
    ->Agent<AgentForDefinitionAnswer>()
    ->Agent<AgentForRelationExplanation>();
