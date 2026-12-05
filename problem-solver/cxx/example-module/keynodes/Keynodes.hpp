/*
 * This source file is part of an OSTIS project. For the latest info, see
 * http://ostis.net Distributed under the MIT License
 */

#pragma once

#include <sc-memory/sc_addr.hpp>
#include <sc-memory/sc_keynodes.hpp>

class Keynodes : public ScKeynodes
{
public:
  // --- уже существовавшие ключевые sc-элементы модуля ---
  static inline ScKeynode const action_search_subdividing{"action_search_subdividing", ScType::ConstNodeClass};
  static inline ScKeynode const nrel_subdividing{"nrel_subdividing", ScType::ConstNodeNonRole};
  static inline ScKeynode const action_search_isomorphic_structures{
      "action_search_isomorphic_structures",
      ScType::ConstNodeClass};
  static inline ScKeynode const nrel_search_result{"nrel_search_result", ScType::ConstNodeNonRole};
  static inline ScKeynode const empty_set{"empty_set", ScType::ConstNodeClass};
  static inline ScKeynode const action_search_minimum_path{"action_search_minimum_path", ScType::ConstNodeClass};
  static inline ScKeynode const action_example_inference{"action_example_inference", ScType::ConstNodeClass};
};

