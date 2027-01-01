#include "campaign.h"
#include "rules.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <sstream>
#include <vector>

namespace sim {
namespace {

constexpr int houseSeats = 400;
constexpr int upperSeatsPerRegion = 7;
constexpr int otherStates = 8;
constexpr int otherStateSeats = 3;
constexpr int allParties = (1 << partyCount) - 1;
constexpr Regions population{90, 88, 76, 64, 38, 52, 74, 68};
constexpr std::array<Parties, regionCount> baseline{{
    {34, 29, 23, 14}, {28, 37, 21, 14}, {24, 39, 16, 21}, {26, 34, 15, 25},
    {30, 22, 37, 11}, {42, 24, 21, 13}, {39, 31, 13, 17}, {35, 29, 16, 20}
}};

bool partyValid(int party) { return party >= 0 && party < partyCount; }
bool blocValid(int bloc) { return bloc > 0 && (bloc & ~allParties) == 0; }
bool contains(int bloc, int party) { return partyValid(party) && (bloc & (1 << party)) != 0; }
int majorityParty(const Parties& counts)
{
    const auto best = std::max_element(counts.begin(), counts.end());
    return law::passes(*best, total(counts), law::Threshold::Majority)
        ? static_cast<int>(best - counts.begin()) : -1;
}

template <std::size_t N>
std::array<int, N> allocate(const std::array<int, N>& weights, int seats)
{
    std::array<int, N> result{};
    std::array<long long, N> remainders{};
    const auto sum = std::accumulate(weights.begin(), weights.end(), 0LL);
    if (sum == 0 || seats <= 0)
        return result;
    int remaining = seats;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const long long product = static_cast<long long>(weights[i]) * seats;
        result[i] = static_cast<int>(product / sum);
        remainders[i] = product % sum;
        remaining -= result[i];
    }
    while (remaining-- > 0) {
        const auto largest = std::max_element(remainders.begin(), remainders.end());
        ++result[largest - remainders.begin()];
        *largest = -1;
    }
    return result;
}

} // namespace

int total(const Parties& chamber) { return std::accumulate(chamber.begin(), chamber.end(), 0); }
int support(const Parties& chamber, int partyMask)
{
    int votes = 0;
    for (int i = 0; i < partyCount; ++i) {
        if (contains(partyMask, i))
            votes += chamber[i];
    }
    return votes;
}

Parties apportion(const Parties& weights, int seats) { return allocate(weights, seats); }

Campaign::Campaign(Scenario scenario) { reset(scenario); }

void Campaign::reset(Scenario scenario)
{
    month = houseDue = federalDue = 0;
    presidentDue = 12;
    houseMonth = congressMonth = -1;
    points = 8;
    player = 0;
    president = scenario == Scenario::Coexistence ? 1 : 0;
    currentMode = nextMode = scenario == Scenario::Assembly ? Mode::Assembly : Mode::Direct;
    premier = caretaker = nominee = -1;
    coalition = nominationBloc = mandate = refusedAppointments = 0;
    senateChoiceDay = -1;
    confidenceLost = termReferendumHeld = false;
    referendum = nextMode == Mode::Direct ? 55 : 42;
    senateChoice = SenateChoice::Pending;
    consecutiveTerms = 1;
    federalHouse = {};
    indirectSenate = {20, 16, 12, 8};
    regionalEffort_ = {};
    enactedKinds_ = 0;
    federalCredit_ = false;
    election = makeElection(10);
}

Result Campaign::advance()
{
    if (month >= houseDue || month >= federalDue || month >= presidentDue)
        return Result::PendingEvent;
    month = std::min({month + 6, houseDue, federalDue, presidentDue});
    return Result::Done;
}

Result Campaign::campaignIn(int region)
{
    if (region < 0 || region >= regionCount)
        return Result::Invalid;
    if (points == 0)
        return Result::NoPoints;
    --points;
    regionalEffort_[region] += 8;
    return Result::Done;
}

Election Campaign::forecastHouse(int thresholdPercent) const
{
    return makeElection(thresholdPercent == 5 ? 5 : 10);
}

Election Campaign::makeElection(int thresholdPercent) const
{
    Election result;
    const auto seats = allocate(population, houseSeats);
    std::array<Parties, regionCount> supportByRegion{};
    for (int i = 0; i < regionCount; ++i) {
        auto& weights = supportByRegion[i];
        weights = baseline[i];
        weights[player] = std::max(1, weights[player] + regionalEffort_[i] + mandate);
        const auto ballots = apportion(weights, population[i] * 100);
        for (int p = 0; p < partyCount; ++p)
            result.votes[p] += ballots[p];
    }
    const int allVotes = total(result.votes);
    for (int i = 0; i < regionCount; ++i) {
        auto eligible = supportByRegion[i];
        for (int p = 0; p < partyCount; ++p) {
            if (result.votes[p] * 100 < allVotes * thresholdPercent)
                eligible[p] = 0;
        }
        result.regionSeats[i] = apportion(eligible, seats[i]);
        const auto direct = apportion(eligible, upperSeatsPerRegion);
        for (int p = 0; p < partyCount; ++p) {
            result.house[p] += result.regionSeats[i][p];
            result.directSenate[p] += direct[p];
        }
    }
    return result;
}

void Campaign::seatHouse(Election elected, bool refreshSenate)
{
    if (!refreshSenate)
        elected.directSenate = election.directSenate;
    election = elected;
    houseMonth = month;
    if (premier >= 0)
        caretaker = premier;
    premier = nominee = -1;
    coalition = nominationBloc = refusedAppointments = 0;
    senateChoice = SenateChoice::Pending;
    senateChoiceDay = -1;
    confidenceLost = false;
    points = 8;
    regionalEffort_ = {};
}

Result Campaign::electHouse(int referendumYes, int thresholdPercent)
{
    const bool regular = month >= houseDue;
    if (houseMonth == month || (!regular && month < federalDue))
        return Result::TooSoon;
    if ((thresholdPercent != 5 && thresholdPercent != 10) || referendumYes < 0 || referendumYes > 100)
        return Result::Invalid;
    if (regular) {
        referendum = referendumYes;
        nextMode = law::passes(referendum, 100, law::Threshold::Half) ? Mode::Direct : Mode::Assembly;
        houseDue = month + 48;
        termReferendumHeld = true;
        enactedKinds_ = 0;
    } else {
        termReferendumHeld = false;
    }
    const bool bound = currentMode == Mode::Assembly && senateChoice == SenateChoice::Joint;
    seatHouse(makeElection(thresholdPercent), houseMonth < 0 || bound);
    return Result::Done;
}

Parties Campaign::federalDelegation(int state) const
{
    if (state == 0)
        return federalHouse;
    if (state < 1 || state > otherStates || congressMonth < 0)
        return {};
    const int strongParty = state % partyCount;
    const int secondary = (state + 1) % partyCount;
    Parties seats{};
    seats[strongParty] = 2;
    seats[secondary] = 1;
    return seats;
}

Result Campaign::renewCongress()
{
    if (month < federalDue)
        return Result::TooSoon;
    if (houseMonth != month)
        return Result::PendingEvent;
    federalHouse = apportion(election.house, 96);
    congressMonth = month;
    federalDue = month + 48;
    federalCredit_ = false;
    return Result::Done;
}

PresidentialRace Campaign::previewPresident(int transferToLeader, int federalLean) const
{
    PresidentialRace race;
    if (houseMonth < 0 || transferToLeader < 0 || transferToLeader > 100 || federalLean < 0 || federalLean >= partyCount)
        return race;
    race.valid = true;
    Parties votes = election.votes;
    if (nextMode == Mode::Direct) {
        // A compact turnout model for the temporary voters from the other eight states.
        votes[federalLean] += 3600;
        for (int p = 0; p < partyCount; ++p)
            votes[p] += 400;
    } else {
        votes = senate();
        for (int p = 0; p < partyCount; ++p)
            votes[p] += election.house[p];
        for (const auto& region : election.regionSeats) {
            const auto delegates = apportion(region, 12);
            for (int p = 0; p < partyCount; ++p)
                votes[p] += delegates[p];
        }
        for (int state = 1; state <= otherStates; ++state)
            votes[(state + federalLean) % partyCount] += otherStateSeats;
    }
    if (consecutiveTerms >= 2 && partyValid(president))
        votes[president] = 0;
    race.first = votes;
    race.winner = majorityParty(votes);
    if (race.winner >= 0)
        return race;
    if (nextMode == Mode::Assembly) {
        std::vector<law::RankedBallot> ballots;
        for (int party = 0; party < partyCount; ++party) {
            if (votes[party] == 0)
                continue;
            std::vector<int> ranking{party};
            for (int p = 0; p < partyCount; ++p) {
                const int next = (federalLean + p) % partyCount;
                if (next != party && votes[next] > 0)
                    ranking.push_back(next);
            }
            ballots.push_back({votes[party], ranking});
        }
        race.winner = law::rankedRunoff(partyCount, ballots).winner;
        return race;
    }
    race.runoff = true;
    Parties order{0, 1, 2, 3};
    std::stable_sort(order.begin(), order.end(), [votes](int left, int right) { return votes[left] > votes[right]; });
    if (votes[order[1]] == votes[order[2]])
        return race;
    race.finalistA = order[0];
    race.finalistB = order[1];
    const int available = votes[order[2]] + votes[order[3]];
    const int transfer = (available * transferToLeader + 50) / 100;
    race.finalA = votes[order[0]] + transfer;
    race.finalB = votes[order[1]] + available - transfer;
    if (race.finalA != race.finalB)
        race.winner = race.finalA > race.finalB ? race.finalistA : race.finalistB;
    return race;
}

Result Campaign::electPresident(int transferToLeader, int federalLean)
{
    if (month < presidentDue)
        return Result::TooSoon;
    const auto race = previewPresident(transferToLeader, federalLean);
    if (!race.valid)
        return Result::Invalid;
    if (race.winner < 0)
        return Result::NoMajority;
    consecutiveTerms = race.winner == president ? consecutiveTerms + 1 : 1;
    president = race.winner;
    if (currentMode != nextMode) {
        if (premier >= 0)
            caretaker = premier;
        premier = nominee = -1;
        coalition = nominationBloc = refusedAppointments = 0;
        senateChoice = SenateChoice::Pending;
        senateChoiceDay = -1;
    }
    currentMode = nextMode;
    presidentDue = month + 72;
    return Result::Done;
}

Result Campaign::chooseSenate(bool takePart, int yes, int daysSinceOpening)
{
    if (currentMode != Mode::Assembly || senateChoice != SenateChoice::Pending)
        return Result::Locked;
    if (houseMonth < 0 || daysSinceOpening < 0 || yes < 0 || yes > total(election.directSenate))
        return Result::Invalid;
    const int elapsed = std::max(daysSinceOpening, (month - houseMonth) * 30);
    if (elapsed < senateChoiceDay)
        return Result::Invalid;
    senateChoiceDay = elapsed;
    senateChoice = elapsed <= 7 && takePart && law::passes(yes, total(election.directSenate), law::Threshold::Majority)
        ? SenateChoice::Joint : SenateChoice::HouseOnly;
    return Result::Done;
}

Result Campaign::nominatePremier(int candidate, int partyMask, int concessions)
{
    if (houseMonth < 0 || premier >= 0)
        return Result::Locked;
    if (!blocValid(partyMask) || !contains(partyMask, candidate))
        return Result::Invalid;
    const int partners = partyMask & ~(1 << candidate);
    const Parties onePerParty{1, 1, 1, 1};
    if ((concessions & partners) != partners || support(onePerParty, concessions) > 2)
        return Result::Invalid;
    if (nominee >= 0 && (nominee != candidate || nominationBloc != partyMask))
        return Result::Locked;
    if (currentMode == Mode::Assembly && senateChoice == SenateChoice::Pending) {
        if ((month - houseMonth) * 30 <= 7)
            return Result::PendingEvent;
        chooseSenate(false, 0, (month - houseMonth) * 30);
    }
    const bool joint = currentMode == Mode::Assembly && senateChoice == SenateChoice::Joint;
    const int votes = support(election.house, partyMask) + (joint ? support(election.directSenate, partyMask) : 0);
    const int electorate = total(election.house) + (joint ? total(election.directSenate) : 0);
    if (!law::passes(votes, electorate, law::Threshold::Majority))
        return Result::NoMajority;
    nominee = candidate;
    nominationBloc = partyMask;
    return Result::Done;
}

Result Campaign::appointPremier(bool refuse)
{
    if (nominee < 0)
        return Result::PendingEvent;
    if (refuse) {
        if (currentMode != Mode::Assembly || refusedAppointments >= 2)
            return Result::Locked;
        ++refusedAppointments;
        return Result::Done;
    }
    premier = nominee;
    coalition = nominationBloc;
    caretaker = nominee = -1;
    nominationBloc = refusedAppointments = 0;
    confidenceLost = false;
    return Result::Done;
}

Result Campaign::noConfidence(int successor, int partyMask, bool fromSenate)
{
    if (premier < 0 || !blocValid(partyMask))
        return Result::Invalid;
    if (fromSenate && (currentMode != Mode::Assembly || senateChoice != SenateChoice::Joint))
        return Result::Locked;
    if (currentMode == Mode::Assembly && (!contains(partyMask, successor) || successor == premier))
        return Result::Invalid;
    const auto& chamber = fromSenate ? election.directSenate : election.house;
    if (!law::passes(support(chamber, partyMask), total(chamber), law::Threshold::Majority))
        return Result::NoMajority;
    if (currentMode == Mode::Assembly) {
        premier = successor;
        coalition = partyMask;
    } else {
        caretaker = premier;
        premier = -1;
        coalition = 0;
        confidenceLost = true;
    }
    return Result::Done;
}

Result Campaign::earlyElection(int daysWithoutReplacement, int thresholdPercent)
{
    if (houseMonth < 0 || month < houseMonth + 12 || month >= houseDue || month >= federalDue)
        return Result::TooSoon;
    if (thresholdPercent != 5 && thresholdPercent != 10)
        return Result::Invalid;
    const bool joint = currentMode == Mode::Assembly && senateChoice == SenateChoice::Joint;
    const bool cabinetDeadlock = currentMode == Mode::Assembly && premier < 0;
    if ((!confidenceLost && !cabinetDeadlock) || nominee >= 0 || daysWithoutReplacement < 21)
        return Result::Locked;
    seatHouse(makeElection(thresholdPercent), joint);
    termReferendumHeld = false;
    return Result::Done;
}

Parties Campaign::senate() const
{
    Parties result = election.directSenate;
    for (int p = 0; p < partyCount; ++p)
        result[p] += indirectSenate[p];
    return result;
}

BillStatus Campaign::stateBill(BillKind kind, int houseBloc, int senateBloc, bool houseReconsider)
{
    if (houseMonth < 0 || !law::passes(support(election.house, houseBloc), total(election.house), law::Threshold::Majority))
        return BillStatus::HouseRejected;
    const auto upper = senate();
    if (kind != BillKind::Budget && !law::passes(support(upper, senateBloc), total(upper), law::Threshold::Majority)) {
        if (kind == BillKind::IdenticalText)
            return BillStatus::SenateRejected;
        if (!houseReconsider)
            return BillStatus::Reconsideration;
    }
    const int bit = 1 << static_cast<int>(kind);
    if (!(enactedKinds_ & bit) && contains(houseBloc, player)) {
        enactedKinds_ |= bit;
        mandate = std::min(15, mandate + 2);
    }
    return BillStatus::Passed;
}

void Campaign::recordFederalBill(bool passed)
{
    if (passed && !federalCredit_) {
        federalCredit_ = true;
        mandate = std::min(15, mandate + 1);
    }
}

std::string Campaign::encode() const
{
    std::ostringstream out;
    out << "2 " << month << ' ' << houseDue << ' ' << federalDue << ' ' << presidentDue << ' '
        << houseMonth << ' ' << congressMonth << ' ' << points << ' ' << player << ' ' << president << ' '
        << consecutiveTerms << ' ' << premier << ' ' << caretaker << ' ' << coalition << ' ' << mandate << ' '
        << referendum << ' ' << refusedAppointments << ' ' << nominee << ' ' << nominationBloc << ' '
        << senateChoiceDay << ' ' << confidenceLost << ' ' << termReferendumHeld << ' '
        << static_cast<int>(currentMode) << ' ' << static_cast<int>(nextMode) << ' ' << static_cast<int>(senateChoice)
        << ' ' << enactedKinds_ << ' ' << federalCredit_;
    const auto write = [&out](const auto& values) { for (int value : values) out << ' ' << value; };
    write(regionalEffort_);
    write(election.votes);
    write(election.house);
    write(election.directSenate);
    for (const auto& seats : election.regionSeats)
        write(seats);
    write(federalHouse);
    write(indirectSenate);
    return out.str();
}

bool Campaign::decode(const std::string& input)
{
    Campaign copy;
    std::istringstream in(input);
    int version, mode, next, senate;
    if (!(in >> version) || version != 2)
        return false;
    in >> copy.month >> copy.houseDue >> copy.federalDue >> copy.presidentDue
       >> copy.houseMonth >> copy.congressMonth >> copy.points >> copy.player >> copy.president
       >> copy.consecutiveTerms >> copy.premier >> copy.caretaker >> copy.coalition >> copy.mandate
       >> copy.referendum >> copy.refusedAppointments >> copy.nominee >> copy.nominationBloc
       >> copy.senateChoiceDay >> copy.confidenceLost >> copy.termReferendumHeld >> mode >> next >> senate
       >> copy.enactedKinds_ >> copy.federalCredit_;
    const auto read = [&in](auto& values) { for (int& value : values) in >> value; };
    read(copy.regionalEffort_);
    read(copy.election.votes);
    read(copy.election.house);
    read(copy.election.directSenate);
    for (auto& seats : copy.election.regionSeats)
        read(seats);
    read(copy.federalHouse);
    read(copy.indirectSenate);
    const auto bounds = [](const auto& values, int limit) {
        return std::all_of(values.begin(), values.end(), [limit](int value) { return value >= 0 && value <= limit; });
    };
    if (!in || mode < 0 || mode > 1 || next < 0 || next > 1 || senate < 0 || senate > 2
        || !partyValid(copy.player) || !partyValid(copy.president) || copy.month < 0 || copy.month > 1000000
        || copy.houseDue < copy.month || copy.federalDue < copy.month || copy.presidentDue < copy.month
        || copy.points < 0 || copy.points > 8 || copy.referendum < 0 || copy.referendum > 100
        || copy.mandate < 0 || copy.mandate > 15 || copy.consecutiveTerms < 1 || copy.consecutiveTerms > 2
        || copy.enactedKinds_ < 0 || copy.enactedKinds_ > 7
        || !bounds(copy.regionalEffort_, 64) || !bounds(copy.election.votes, 55000)
        || !bounds(copy.election.house, 400) || !bounds(copy.election.directSenate, 56)
        || !bounds(copy.federalHouse, 96) || !bounds(copy.indirectSenate, 56)
        || (!partyValid(copy.premier) && copy.premier != -1) || (!partyValid(copy.nominee) && copy.nominee != -1)
        || (!partyValid(copy.caretaker) && copy.caretaker != -1))
        return false;
    for (const auto& seats : copy.election.regionSeats) {
        if (!bounds(seats, 400))
            return false;
    }
    copy.currentMode = static_cast<Mode>(mode);
    copy.nextMode = static_cast<Mode>(next);
    copy.senateChoice = static_cast<SenateChoice>(senate);
    *this = copy;
    return true;
}

} // namespace sim
