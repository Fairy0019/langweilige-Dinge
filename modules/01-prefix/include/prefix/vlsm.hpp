#pragma once

#include "prefix/ip.hpp"
#include "prefix/level.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace prefix {

// Usable host addresses in a prefix:
//   /0../30 -> 2^(32 - len) - 2  (network + broadcast excluded)
//   /31     -> 2                 (RFC 3021 point-to-point link)
//   /32     -> 1                 (single host)
std::uint64_t usable_hosts(std::uint8_t length);
std::uint64_t usable_hosts(const IpPrefix& prefix);

// Smallest prefix length that can hold `hosts` usable addresses.
// Returns nullopt for 0 hosts or more hosts than IPv4 can address.
std::optional<std::uint8_t> required_prefix_length(std::uint64_t hosts);

// Counts routes after maximal sibling aggregation, e.g.
// 10.0.0.0/25 + 10.0.0.128/25 -> 10.0.0.0/24 (1 route).
// Precondition: prefixes are disjoint (overlapping input is not meaningful here).
std::size_t count_aggregated_routes(std::vector<IpPrefix> prefixes);

struct Allocation {
    std::string subnet;
    IpPrefix prefix;
};

struct SubnetAllocation {
    std::string subnet;
    IpPrefix prefix;
    std::uint64_t required_hosts = 0;
    std::uint64_t usable = 0;
    std::uint64_t address_count = 0;
    std::uint64_t wasted_addresses = 0; // address_count - required_hosts
};

struct VlsmSolution {
    bool feasible = false;
    std::string error;
    std::vector<SubnetAllocation> allocations; // same order as level.requests
    std::uint64_t allocated_addresses = 0;
    std::size_t aggregated_routes = 0;
};

// First-fit decreasing VLSM packing inside level.base_block.
VlsmSolution solve_vlsm(const Level& level);

struct PlanValidation {
    bool complete = false; // every requested subnet has an allocation
    bool valid = false;    // complete and no errors
    std::vector<std::string> errors;
    std::vector<SubnetAllocation> allocations; // one entry per provided known subnet
};

PlanValidation validate_plan(const Level& level, const std::vector<Allocation>& allocations);

struct PlanScore {
    bool valid = false;
    int stars = 0; // 0..3
    int score = 0; // 0..100
    std::uint64_t required_total = 0;
    std::uint64_t allocated_total = 0;
    std::uint64_t optimal_allocated = 0;
    std::uint64_t extra_waste = 0; // allocated_total - optimal_allocated
    double waste_rate = 0.0;       // (allocated_total - required_total) / allocated_total
    std::size_t aggregated_routes = 0;
    std::size_t optimal_routes = 0;
    std::vector<std::string> errors;
};

PlanScore score_plan(const Level& level, const std::vector<Allocation>& allocations);

std::string format_score(const PlanScore& score);
std::string format_plan_tree(const Level& level, const std::vector<Allocation>& allocations);

} // namespace prefix
