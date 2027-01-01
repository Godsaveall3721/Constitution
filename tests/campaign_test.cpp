#include "campaign.h"

#include <cstdlib>
#include <iostream>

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
    using namespace sim;
    Campaign game;
    check(game.advance() == Result::PendingEvent, "do not skip a due election");
    check(game.renewCongress() == Result::PendingEvent, "state election precedes federal transfer");
    const auto baseline = game.election.votes[0];
    for (int i = 0; i < 8; ++i)
        check(game.campaignIn(0) == Result::Done, "campaign resources");
    check(game.campaignIn(0) == Result::NoPoints, "campaign resources cannot overdraw");
    check(game.electHouse(49, 10) == Result::Done, "regular election");
    check(total(game.election.house) == 400 && total(game.election.directSenate) == 56, "seat counts");
    check(game.election.votes[0] > baseline, "campaign changes results");
    check(game.nextMode == Mode::Assembly, "referendum route");
    check(game.renewCongress() == Result::Done && total(game.federalHouse) == 96, "dual mandate");
    const auto originalSnapshot = game.federalHouse;

    check(game.nominatePremier(0, 3, 2) == Result::PendingEvent, "senate first decides whether to form a government");
    check(game.chooseSenate(true, 29, 7) == Result::Done && game.senateChoice == SenateChoice::Joint, "joint formation majority");
    check(game.chooseSenate(false, 0, 1) == Result::Locked, "joint formation is binding");
    check(game.nominatePremier(2, 3, 2) == Result::Invalid, "nominee belongs to a supporting party");
    check(game.nominatePremier(0, 7, 2) == Result::Invalid, "coalition needs promises");
    check(game.nominatePremier(0, 15, 14) == Result::Invalid, "concession budget limits grand coalitions");
    check(game.nominatePremier(0, 7, 6) == Result::Done, "joint meeting elects premier");
    check(game.appointPremier(true) == Result::Done && game.appointPremier(true) == Result::Done, "two appointment refusals");
    check(game.appointPremier(true) == Result::Locked && game.appointPremier(false) == Result::Done, "parliament confirms premier");
    check(game.premier == 0, "premier takes office");
    check(game.noConfidence(1, 15, true) == Result::Done && game.premier == 1, "constructive replacement by elected senators");
    check(game.stateBill(BillKind::IdenticalText, 15, 0, true) == BillStatus::SenateRejected, "absolute bicameral route");
    check(game.stateBill(BillKind::Ordinary, 15, 0, false) == BillStatus::Reconsideration, "ordinary bill goes to reconsideration");
    check(game.stateBill(BillKind::Ordinary, 15, 0, true) == BillStatus::Passed, "ordinary bill can clear reconsideration");
    const auto mandate = game.mandate;
    game.stateBill(BillKind::Ordinary, 15, 0, true);
    check(game.mandate == mandate, "the same class cannot repeatedly award a bonus");
    check(game.advance() == Result::Done && game.advance() == Result::Done && game.month == 12, "advance to presidential election");
    check(game.advance() == Result::PendingEvent, "must resolve presidential vote");
    const auto race = game.previewPresident(50, 0);
    check(race.valid && race.winner >= 0 && game.electPresident(50, 0) == Result::Done, "assembly election");
    check(game.federalHouse == originalSnapshot, "presidential race does not alter congress composition");
    Campaign restored;
    check(restored.decode(game.encode()) && restored.encode() == game.encode(), "save and reload");
    const auto saved = restored.encode();
    check(!restored.decode("2 -9") && restored.encode() == saved, "malformed save leaves existing state intact");

    Campaign direct(Scenario::Direct);
    check(direct.electHouse(50, 5) == Result::Done && direct.nextMode == Mode::Direct, "half is enough in referendum");
    check(direct.renewCongress() == Result::Done, "federal congress seated");
    const auto federalSeats = direct.federalHouse;
    check(direct.chooseSenate(true, 32, 1) == Result::Locked, "joint cabinet only in assembly mode");
    check(direct.nominatePremier(0, 7, 6) == Result::Done && direct.appointPremier(false) == Result::Done, "direct-mode confidence vote");
    check(direct.noConfidence(0, 15, false) == Result::Done && direct.caretaker == 0, "direct-mode no-confidence leaves caretaker");
    check(direct.earlyElection(21, 10) == Result::TooSoon, "first twelve months protected");
    direct.advance();
    direct.advance();
    check(direct.earlyElection(20, 10) == Result::Locked, "early-election procedural case still pending");
    check(direct.earlyElection(21, 10) == Result::Done && direct.federalHouse == federalSeats, "early state election preserves federal members");
    check(direct.houseDue == 48 && !direct.termReferendumHeld && direct.nextMode == Mode::Direct, "early election preserves dates and presidential mode");
    check(direct.previewPresident(60, 0).valid && direct.electPresident(60, 0) == Result::Done, "direct election and runoff");
}
