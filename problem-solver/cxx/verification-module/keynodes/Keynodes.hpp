#pragma once

#include <sc-memory/sc_addr.hpp>
#include <sc-memory/sc_keynodes.hpp>

class Keynodes : public ScKeynodes
{
public:
  // --- верификация БЗ ---
  static inline ScKeynode const action_evaluate_kb_element_correctness{
      "action_evaluate_kb_element_correctness", ScType::ConstNodeClass};
  static inline ScKeynode const nrel_verification_result{"nrel_verification_result", ScType::ConstNodeNonRole};
  static inline ScKeynode const rrel_convention_violation{"rrel_convention_violation", ScType::ConstNodeRole};
  
  // действие своей проверки
static inline ScKeynode const action_check_kb_element_logic{"action_check_kb_element_logic", ScType::ConstNodeClass};

// отношения
static inline ScKeynode const nrel_inclusion{"nrel_inclusion", ScType::ConstNodeNonRole};   // включение*
static inline ScKeynode const nrel_domain{"nrel_domain", ScType::ConstNodeNonRole};         // область определения*

// языки
static inline ScKeynode const lang_ru{"lang_ru", ScType::ConstNodeClass};
static inline ScKeynode const lang_en{"lang_en", ScType::ConstNodeClass};

// роли
static inline ScKeynode const rrel_contradiction_kind{"rrel_contradiction_kind", ScType::ConstNodeRole}; // вид противоречия'
static inline ScKeynode const rrel_participant{"rrel_participant", ScType::ConstNodeRole};               // участник'

  static inline ScKeynode const nrel_definition{"nrel_definition", ScType::ConstNodeNonRole}; // отношение «определение»
  static inline ScKeynode const subject_domain{"subject_domain", ScType::ConstNodeClass};
  static inline ScKeynode const rrel_maximum_studied_object_class{"rrel_maximum_studied_object_class", ScType::ConstNodeRole};
  static inline ScKeynode const rrel_not_maximum_studied_object_class{"rrel_not_maximum_studied_object_class", ScType::ConstNodeRole};
  static inline ScKeynode const rrel_explored_relation{"rrel_explored_relation", ScType::ConstNodeNonRole};
  
  static inline ScKeynode const action_verify_kb_fragment{"action_verify_kb_fragment", ScType::ConstNodeClass};
  static inline ScKeynode const concept_verification_finished{"concept_verification_finished", ScType::ConstNode};
  static inline ScKeynode const concept_verification_partial{"concept_verification_partial", ScType::ConstNode};
  static inline ScKeynode const concept_violations_found{"concept_violations_found", ScType::ConstNode};
  static inline ScKeynode const concept_violations_not_found{"concept_violations_not_found", ScType::ConstNode};
  static inline ScKeynode const rrel_verification_status{"rrel_verification_status", ScType::ConstNodeRole};
  static inline ScKeynode const rrel_verification_result{"rrel_verification_result", ScType::ConstNodeRole};
  static inline ScKeynode const rrel_verification_report{"rrel_verification_report", ScType::ConstNodeRole};
  
  // классы sc-элементов для классификации узлов БЗ
  static inline ScKeynode const sc_node_class{"sc_node_class", ScType::ConstNodeClass};
  static inline ScKeynode const sc_node_role_relation{"sc_node_role_relation", ScType::ConstNodeClass};
  static inline ScKeynode const sc_node_non_role_relation{"sc_node_non_role_relation", ScType::ConstNodeClass};
  
  // --- тексты определения/пояснения: обе формы представления ---
static inline ScKeynode const nrel_explanation{"nrel_explanation", ScType::ConstNodeNonRole};
static inline ScKeynode const definition{"definition", ScType::ConstNodeClass};
static inline ScKeynode const explanation{"explanation", ScType::ConstNodeClass};
static inline ScKeynode const nrel_sc_text_translation{"nrel_sc_text_translation", ScType::ConstNodeNonRole};
static inline ScKeynode const rrel_example{"rrel_example", ScType::ConstNodeRole};
  
  // --- agent_for_completeness_check: языковая полнота ---
  static inline ScKeynode const required_languages{"required_languages", ScType::ConstNode};
  static inline ScKeynode const concept_translation_gap{"concept_translation_gap", ScType::ConstNodeClass};  // пробел перевода
  static inline ScKeynode const rrel_missing_translation{"rrel_missing_translation", ScType::ConstNodeRole};
  static inline ScKeynode const rrel_gap_language{"rrel_gap_language", ScType::ConstNodeRole};                // язык пробела'
  static inline ScKeynode const rrel_gap_type{"rrel_gap_type", ScType::ConstNodeRole};                        // тип пробела'
  static inline ScKeynode const concept_missing_explanation{"concept_missing_explanation", ScType::ConstNode};
  static inline ScKeynode const concept_empty_text{"concept_empty_text", ScType::ConstNode};
  static inline ScKeynode const concept_untranslated{"concept_untranslated", ScType::ConstNode};
  static inline ScKeynode const concept_language_mismatch{"concept_language_mismatch", ScType::ConstNode};
  
  // --- agent_for_verification_report ---
  static inline ScKeynode const action_compose_verification_report{"action_compose_verification_report", ScType::ConstNodeClass};
  static inline ScKeynode const concept_verification_report{"concept_verification_report", ScType::ConstNodeClass}; // сводный отчет верификации
  static inline ScKeynode const rrel_remark{"rrel_remark", ScType::ConstNodeRole};                  // замечание'
  static inline ScKeynode const rrel_remark_type{"rrel_remark_type", ScType::ConstNodeRole};        // тип замечания'
  static inline ScKeynode const rrel_severity{"rrel_severity", ScType::ConstNodeRole};              // серьезность'
  static inline ScKeynode const rrel_remark_element{"rrel_remark_element", ScType::ConstNodeRole};  // элемент с замечанием'
  static inline ScKeynode const rrel_remark_fix{"rrel_remark_fix", ScType::ConstNodeRole};          // предлагаемое исправление'
  static inline ScKeynode const rrel_report_fragment{"rrel_report_fragment", ScType::ConstNodeRole};// проверенный фрагмент'
  static inline ScKeynode const concept_severity_error{"concept_severity_error", ScType::ConstNode};     // ошибка
  static inline ScKeynode const concept_severity_warning{"concept_severity_warning", ScType::ConstNode}; // предупреждение
  
  // пробелы по языкам (отдельно от структурных нарушений!)
  static inline ScKeynode const concept_missing_idtf_in_language{"concept_missing_idtf_in_language", ScType::ConstNode};
  static inline ScKeynode const concept_missing_definition_in_language{"concept_missing_definition_in_language", ScType::ConstNode};
  static inline ScKeynode const concept_missing_explanation_in_language{"concept_missing_explanation_in_language", ScType::ConstNode};
  // язык замечания в отчёте
  static inline ScKeynode const rrel_remark_language{"rrel_remark_language", ScType::ConstNodeRole};

  // классы нарушений (каждое найденное нарушение — экземпляр одного из них)
  static inline ScKeynode const concept_missing_main_idtf{"concept_missing_main_idtf", ScType::ConstNodeClass};
  static inline ScKeynode const concept_missing_definition{"concept_missing_definition", ScType::ConstNodeClass};
  static inline ScKeynode const concept_missing_subject_domain{"concept_missing_subject_domain", ScType::ConstNodeClass};
  static inline ScKeynode const concept_dangling_element{"concept_dangling_element", ScType::ConstNodeClass};
  static inline ScKeynode const concept_missing_system_idtf{"concept_missing_system_idtf", ScType::ConstNodeClass};
  static inline ScKeynode const concept_duplicate_system_idtf{"concept_duplicate_system_idtf", ScType::ConstNodeClass};
  static inline ScKeynode const concept_idtf_prefix_mismatch{"concept_idtf_prefix_mismatch", ScType::ConstNodeClass};
  static inline ScKeynode const concept_contradiction{"concept_contradiction", ScType::ConstNodeClass};
  static inline ScKeynode const concept_duplicate_concepts{"concept_duplicate_concepts", ScType::ConstNode};
  static inline ScKeynode const concept_relation_domain_violation{"concept_relation_domain_violation", ScType::ConstNode};
};


