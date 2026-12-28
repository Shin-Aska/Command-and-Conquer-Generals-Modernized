/* Host-selected simulation enhancements. Bits are stable save/network identifiers. */
#pragma once
#ifndef __MATCH_RULES_H__
#define __MATCH_RULES_H__

enum MatchRuleFlag
{
  MATCH_RULE_ENHANCED_GRID_PATH = 1u << 0,
  MATCH_RULE_ENHANCED_GROUP_STEERING = 1u << 1,
  MATCH_RULE_ENHANCED_STRATEGIC_AI = 1u << 2,
  MATCH_RULE_ENHANCED_AI_EARNINGS = 1u << 3,
  MATCH_RULE_WORKER_RETURN_TO_SUPPLY = 1u << 4,
  MATCH_RULE_CASH_TRANSFER = 1u << 5,
  MATCH_RULE_SHARED_EXPERIENCE = 1u << 6,
  MATCH_RULE_EXPERIENCE_HEALING = 1u << 7,
  MATCH_RULE_NORMALIZED_TUNNEL_HEALING = 1u << 8,
  MATCH_RULE_ENHANCED_RALLY_ORDERS = 1u << 9,
  MATCH_RULE_ENHANCED_PROJECTILE_FLIGHT = 1u << 10,
  MATCH_RULE_ENHANCED_AIRCRAFT_FLIGHT = 1u << 11,
  MATCH_RULE_REPEAT_PRODUCTION = 1u << 12,
  MATCH_RULE_AUTO_BUILDING = 1u << 13,
  MATCH_RULE_REVISED_UNIT_LIMIT = 1u << 14
};
const int MATCH_RULES_VERSION_CURRENT = 2;
const unsigned int MATCH_RULE_SUPPORTED_MASK = (1u << 15) - 1;
// Supported historical Reforged records retain the enhancements which were unconditional then.
const unsigned int MATCH_RULE_LEGACY_MASK = (1u << 12) - 1;
#endif
