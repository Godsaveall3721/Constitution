#include "campaign.h"

#include <cstdlib>
#include <iostream>
#include <sstream>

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
    constexpr int all = (1 << partyCount) - 1;
    constexpr LegislatureConfig chambers{{90000000, 88000000, 76000000, 64000000, 38000000, 52000000, 74000000, 68000000},
                                         {65, 56, 31, 63, 19, 15, 0, 55}};
    constexpr int newHouseSize = 1219;
    Campaign federation(chambers);
    Parties projected{};
    for (int i = 0; i < 9; ++i) {
        const auto state = federation.forecastFederalDelegation(i);
        for (int p = 0; p < partyCount; ++p)
            projected[p] += state[p];
    }
    check(total(projected) == 1523 && projected[0] > 913 && projected[socialistParty] > 0
          && projected[socialistParty] < 153, "federal seats come from all state citizens chambers");
    check(federation.districtHouseSeats(0) == 200 && federation.districtHouseSeats(2) == 168,
          "regional quota uses complete groups of 450000 citizens");
    check(total(federation.forecastFederalDelegation(1)) == 65 && total(federation.forecastFederalDelegation(7)) == 0,
          "member-state chamber sizes are respected");
    StateVoteWeights generated;
    generated.fill({60, 33, 7});
    generated.back() = {60, 32, 7};
    check(federation.electOtherHouses(&generated) == Result::Invalid && federation.otherHouseMonth == -1,
          "an invalid state forecast does not register any delegations");
    generated.back() = {61, 32, 7};
    check(federation.electOtherHouses(&generated) == Result::Done
          && federation.forecastFederalDelegation(1) == apportion(generated.front(), 65),
          "registered state elections use the supplied forecasts");
    Campaign legacyV4(chambers);
    auto previousSave = federation.encode();
    for (int field = 0; field < 7; ++field)
        previousSave.erase(previousSave.find_last_of(' '));
    previousSave[0] = '4';
    check(legacyV4.decode(previousSave) && legacyV4.encode() == federation.encode(), "v4 save keeps seats and dates");
    previousSave[0] = '5';
    check(legacyV4.decode(previousSave) && legacyV4.elapsedDay() == 0, "v5 opens at the first day of the saved month");
    check(federation.forecastFederalDelegation(0)[socialistParty] == 0, "Republic contributes no Socialist federal delegates");
    check(federation.election.house[socialistParty] == 0 && federation.senate()[socialistParty] == 0,
          "Republic two-chamber admission rule");
    check(!reachesRepublicAdmission(99, 1000) && reachesRepublicAdmission(100, 1000)
          && reachesRepublicAdmission(101, 1000) && !reachesRepublicAdmission(0, 0),
          "Republic admission includes exactly ten percent of a valid vote");
    Campaign socialist(chambers);
    socialist.player = socialistParty;
    socialist.mandate = 15;
    for (int i = 0; i < 8; ++i)
        socialist.campaignIn(0);
    const auto socialistForecast = socialist.forecastHouse();
    check(socialistForecast.votes[socialistParty] > 0 && socialistForecast.house[socialistParty] == 0
          && socialistForecast.directSenate[socialistParty] == 0,
          "Socialist votes count below the ten percent admission threshold");

    Campaign game(chambers);
    check(game.advance() == Result::PendingEvent, "do not skip a due election");
    check(game.renewCongress() == Result::PendingEvent, "state election precedes federal transfer");
    const auto baseline = game.election.votes[0];
    for (int i = 0; i < 8; ++i)
        check(game.campaignIn(0) == Result::Done, "campaign resources");
    check(game.campaignIn(0) == Result::NoPoints, "campaign resources cannot overdraw");
    check(game.electHouse(49) == Result::Done, "regular election");
    check(total(game.election.house) == newHouseSize && total(game.election.directSenate) == 56, "seat counts");
    for (int i = 0; i < regionCount; ++i)
        check(total(game.election.regionSeats[i]) == chambers.population[i] / citizensPerHouseSeat,
              "each district has at least the constitutional population per seat");
    check(game.election.votes[0] > baseline, "campaign changes results");
    check(game.nextMode == Mode::Assembly, "referendum route");
    check(game.renewCongress() == Result::PendingEvent, "other citizens chambers are also required");
    check(game.electOtherHouses() == Result::Done, "other citizens chambers return new members");
    check(game.renewCongress() == Result::Done && game.federalHouse == game.election.house, "all new state deputies hold dual mandate");
    const auto originalSnapshot = game.federalHouse;

    check(game.nominatePremier(0, 3, 2) == Result::PendingEvent, "senate first decides whether to form a government");
    check(game.chooseSenate(true, 29, 7) == Result::Done && game.senateChoice == SenateChoice::Joint, "joint formation majority");
    check(game.chooseSenate(false, 0, 1) == Result::Locked, "joint formation is binding");
    check(game.nominatePremier(2, 3, 2) == Result::Invalid, "nominee belongs to a supporting party");
    check(game.nominatePremier(0, 7, 2) == Result::Invalid, "coalition needs promises");
    check(game.nominatePremier(0, all, 14) == Result::Invalid, "concession masks cannot refer to a retired party");
    check(game.nominatePremier(3, 7, 6) == Result::Done, "joint meeting elects a named candidate");
    check(game.appointPremier(true) == Result::Done && game.appointPremier(true) == Result::Done, "two appointment refusals");
    check(game.appointPremier(true) == Result::Locked && game.appointPremier(false) == Result::Done, "parliament confirms premier");
    check(game.premier == 3, "premier takes office with their personal ID");
    check(game.noConfidence(4, all, true) == Result::Done && game.premier == 4, "constructive replacement by elected senators");
    check(game.stateBill(BillKind::IdenticalText, all, 0, true) == BillStatus::SenateRejected, "absolute bicameral route");
    check(game.stateBill(BillKind::Ordinary, all, 0, false) == BillStatus::Reconsideration, "ordinary bill goes to reconsideration");
    const auto mandate = game.mandate;
    check(game.stateBill(BillKind::Ordinary, all, 0, true) == BillStatus::Passed && game.mandate == mandate,
          "ordinary bill can clear the senate objection and still needs presidential signature");
    check(game.maintainsStateBill(BillKind::Ordinary, all, all)
          && !game.maintainsStateBill(BillKind::Ordinary, all, 0)
          && game.maintainsStateBill(BillKind::Budget, all, 0), "state presidential reconsideration uses applicable chambers");
    game.recordStateBill(BillKind::Ordinary, true);
    game.recordStateBill(BillKind::Ordinary, true);
    check(game.mandate == mandate + 2, "a published bill credits its class once");
    check(game.advance() == Result::Done && game.advance() == Result::Done && game.month == 12, "advance to presidential election");
    check(game.advance() == Result::PendingEvent, "must resolve presidential vote");
    const Parties slate{6, 7, 8};
    const auto race = game.previewPresident(50, 0, slate);
    check(race.valid && race.winner >= 0 && game.electPresident(50, 0, slate) == Result::Done
          && game.president == slate[race.winner], "assembly election installs the named candidate");
    check(game.federalHouse == originalSnapshot, "presidential race does not alter congress composition");
    Campaign restored(chambers);
    check(restored.decode(game.encode()) && restored.encode() == game.encode(), "save and reload");
    const auto saved = restored.encode();
    check(!restored.decode("2 -9") && restored.encode() == saved, "malformed save leaves existing state intact");

    std::ostringstream previous;
    previous << "2 6 48 48 12 0 0 6 0 1 1 3 -1 11 4 42 0 -1 0 3 0 1 1 1 2 0 0"
             << " 16 0 0 0 0 0 0 0 15000 20000 5000 15000"
             << " 96 104 32 168 20 24 2 10";
    for (int region = 0; region < regionCount; ++region)
        previous << " 12 13 4 21";
    previous << " 24 28 6 38 20 16 12 8";
    Campaign migrated(chambers);
    check(migrated.decode(previous.str()) && migrated.elapsedDay() % daysPerMonth == 0, "v2 party and quota migration");
    check(migrated.month == 6 && migrated.player == 1 && migrated.president == 0 && migrated.premier == 1,
          "migration preserves timeline and maps officeholders");
    check(migrated.coalition == 3 && total(migrated.election.house) == newHouseSize
          && migrated.federalHouse == migrated.election.house && migrated.senate()[socialistParty] == 0
          && migrated.federalHouse[socialistParty] == 0, "migration recalculates chamber sizes and preserves party affiliation");

    auto boundaries = chambers;
    boundaries.population[0] = 899999;
    boundaries.population[1] = 900000;
    const Campaign rounded(boundaries);
    check(rounded.districtHouseSeats(0) == 1 && rounded.districtHouseSeats(1) == 2,
          "district just below a second quota cannot receive a second seat");

    Campaign direct(chambers, Scenario::Direct);
    check(direct.electHouse(50) == Result::Done && direct.nextMode == Mode::Direct, "half is enough in referendum");
    check(direct.electOtherHouses() == Result::Done && direct.renewCongress() == Result::Done, "federal congress seated");
    const auto federalSeats = direct.federalHouse;
    check(direct.chooseSenate(true, 32, 1) == Result::Locked, "joint cabinet only in assembly mode");
    check(direct.nominatePremier(0, 7, 6) == Result::Done && direct.appointPremier(false) == Result::Done, "direct-mode confidence vote");
    check(direct.noConfidence(0, all, false) == Result::Done && direct.caretaker == 0, "direct-mode no-confidence leaves caretaker");
    check(direct.earlyElection(21) == Result::TooSoon, "first twelve months protected");
    direct.advance();
    direct.advance();
    check(direct.earlyElection(20) == Result::Locked, "early-election procedural case still pending");
    direct.player = 1;
    for (int i = 0; i < 8; ++i)
        direct.campaignIn(0);
    check(direct.earlyElection(21) == Result::Done && direct.election.house != federalSeats
          && direct.federalHouse == federalSeats && total(direct.federalDelegation(4)) == 63,
          "early state election changes the state chamber and preserves federal members");
    check(direct.houseDue == 48 && !direct.termReferendumHeld && direct.nextMode == Mode::Direct, "early election preserves dates and presidential mode");
    check(direct.previewPresident(60, 0).valid && direct.electPresident(60, 0) == Result::Done, "direct election and runoff");

    Campaign clock(chambers, Scenario::Direct);
    check(clock.advanceTo(12) == Result::PendingEvent, "a date jump cannot bypass the opening election");
    check(clock.politicalAction(true, PoliticalAction::Hearing) == Result::PendingEvent,
          "committee work needs a seated chamber");
    check(clock.electHouse(55) == Result::Done && clock.electOtherHouses() == Result::Done
          && clock.renewCongress() == Result::Done, "calendar test completes the opening election");
    const auto before = clock.previewPresident(50, 0).first;
    check(clock.politicalAction(false, PoliticalAction::Hearing) == Result::Done
          && clock.politicalAction(false, PoliticalAction::Address) == Result::Done
          && clock.agenda(false).approval == 57, "a hearing and policy address build shared support");
    check(clock.politicalAction(false, PoliticalAction::Consult) == Result::Locked,
          "each institution responds to an issue once per month");
    check(clock.politicalAction(true, PoliticalAction::Consult) == Result::Done
          && clock.politicalAction(true, PoliticalAction::Negotiate) == Result::Done && clock.mandate == 2,
          "joint negotiations earn campaigning influence");
    check(clock.previewPresident(50, 0).first[0] > before[0], "approval affects the direct election forecast");
    check(clock.advanceTo(16) == Result::Done && clock.month == 0 && clock.elapsedDay() == 16,
          "calendar advances within a month");
    Campaign continued(chambers);
    check(continued.decode(clock.encode()) && continued.encode() == clock.encode()
          && continued.agenda(false).president == PoliticalAction::Address, "date and activities survive a save");
    check(clock.advanceTo(30) == Result::Done && clock.agenda(false).approval == 56
          && clock.agenda(false).president == PoliticalAction::None, "monthly agenda changes and approval fades");
    check(clock.advanceTo(9999) == Result::Done && clock.elapsedDay() == 360
          && clock.advanceTo(361) == Result::PendingEvent, "a jump stops on the exact day a presidential election is due");

}
