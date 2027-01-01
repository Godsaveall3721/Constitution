#include "rules.h"

#include <cstdlib>
#include <iostream>

using namespace law;

namespace {
void check(bool condition, const char* name)
{
    if (!condition) {
        std::cerr << "Failed: " << name << '\n';
        std::exit(1);
    }
}
}

int main()
{
    check(passes(5, 10, Threshold::Half), "referendum accepts half");
    check(!passes(5, 10, Threshold::Majority), "strict majority");
    check(passes(6, 9, Threshold::TwoThirds), "two thirds accepts boundary");
    check(!passes(6, 9, Threshold::OverTwoThirds), "quorum strictly above two thirds");
    check(requiredVotes(8, Threshold::FourSevenths) == 5, "regional amendment request");
    check(requiredVotes(8, Threshold::FiveSevenths) == 6, "regional amendment approval");
    check(!passes(10, 9, Threshold::TwoThirds), "invalid count");

    FederalBill exclusive(BillKind::FederalExclusive);
    check(exclusive.congress(0, {6, 10}) == Error::None && exclusive.deadline() == 30, "objection window");
    check(exclusive.council(30, {}, false) == Error::TooEarly, "day thirty still open");
    check(exclusive.council(31, {}, true) == Error::TooLate, "late objection");
    check(exclusive.council(30, {}, true) == Error::None && exclusive.stage() == Stage::CongressOverride, "valid objection");
    check(exclusive.congress(32, {6, 10}) == Error::None && exclusive.deadline() == 42, "override and veto deadline");
    check(exclusive.president(43, true, true) == Error::TooLate, "late veto");
    check(exclusive.president(42, true, false) == Error::MissingText, "reason required");
    check(exclusive.president(42, true, true) == Error::None, "veto");
    check(exclusive.reconsider(43, {7, 10}, {}, false) == Error::None && exclusive.inForce(), "override becomes effective");
    check(exclusive.deadline() == 48, "publication deadline");
    check(exclusive.president(49, false, false) == Error::None && exclusive.stage() == Stage::Published, "late publication record");

    FederalBill noObjection(BillKind::FederalExclusive);
    noObjection.congress(4, {6, 10});
    noObjection.council(35, {}, false);
    check(noObjection.president(34, false, false) == Error::InvalidDay, "no action before receipt");

    FederalBill shared(BillKind::CouncilConsent);
    check(shared.congress(1, {8, 10}) == Error::None, "congress approval");
    check(shared.council(2, {8, 10}, false) == Error::MissingText, "same text required");
    check(shared.council(2, {6, 10}, true) == Error::None && !shared.inForce(), "council consent");
    check(shared.president(3, true, true) == Error::None, "shared veto");
    check(shared.reconsider(4, {8, 10}, {6, 10}, true) == Error::None && shared.stage() == Stage::Closed,
          "missing council supermajority");

    const auto result = rankedRunoff(3, {{7, {0, 1, 2}}, {6, {1, 0}}, {2, {2, 1}}});
    check(result.valid && result.winner == 1 && result.rounds.size() == 2, "transfer ballots to next preference");
    check(rankedRunoff(2, {{1, {0}}, {1, {1}}}).winner == -1, "no invented tie-break");
    check(!rankedRunoff(2, {{1, {1, 1}}}).valid, "duplicate preference");
}
