#include "campaign.h"
#include "rules.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <sstream>
#include <vector>

namespace sim {
namespace {

constexpr int upperSeatsPerRegion = 7;
constexpr int allParties = (1 << partyCount) - 1;
constexpr std::array<Parties, regionCount> baseline{{
    {62, 34, 4}, {64, 33, 3}, {68, 30, 2}, {63, 34, 3},
    {57, 39, 4}, {63, 34, 3}, {61, 37, 2}, {56, 40, 4}
}};

// FU.9 presidential assembly sample: three whole votes per outside state.
constexpr std::array<Parties, otherStateCount> presidentialDelegations{{
    {2, 0, 1}, {1, 1, 1}, {2, 0, 1}, {1, 0, 2},
    {2, 0, 1}, {1, 0, 2}, {1, 1, 1}, {2, 0, 1}
}};
constexpr Parties onePerParty{1, 1, 1};
constexpr std::array<int, 4> previousParties{1, 0, 2, 1};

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

bool reachesRepublicAdmission(int votes, int validVotes)
{
    return law::Vote{votes, validVotes}.valid()
        && votes * 100LL >= validVotes * 1LL * republicAdmissionPercent;
}

Campaign::Campaign(LegislatureConfig config, Scenario scenario) : legislature_(config) { reset(scenario); }

void Campaign::reset(Scenario scenario)
{
    month = houseDue = federalDue = 0;
    dayInMonth_ = 0;
    agendas_ = {};
    presidentDue = 12;
    houseMonth = congressMonth = otherHouseMonth = -1;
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
    electedOtherHouses_ = {};
    federalOtherHouses_ = {};
    indirectSenate = apportion({federalPartyBaseline[0], federalPartyBaseline[1], 0}, 56);
    regionalEffort_ = {};
    enactedKinds_ = 0;
    federalCredit_ = false;
    election = forecastHouse();
}

int Campaign::nextElectionDay() const
{
    const int due = std::min({houseDue, federalDue, presidentDue});
    return std::min(due, lastCampaignMonth + 1) * daysPerMonth;
}

Result Campaign::advance()
{
    return advanceTo(std::min(elapsedDay() + 6 * daysPerMonth, lastCampaignDay));
}

Result Campaign::advanceTo(int day)
{
    if (day <= elapsedDay() || day > lastCampaignDay)
        return Result::Invalid;
    const int due = nextElectionDay();
    if (elapsedDay() >= due)
        return Result::PendingEvent;

    const int destination = std::min(day, due);
    const int newMonth = destination / daysPerMonth;
    const int months = newMonth - month;
    if (months > 0) {
        for (auto& agenda : agendas_) {
            const int change = std::clamp(50 - agenda.approval, -months, months);
            agenda = {agenda.approval + change};
        }
    }
    month = newMonth;
    dayInMonth_ = destination % daysPerMonth;
    return Result::Done;
}

Result Campaign::politicalAction(bool federal, PoliticalAction action)
{
    auto& agenda = agendas_[federal];
    const bool presidential = action == PoliticalAction::Address || action == PoliticalAction::Consult;
    if (!presidential && action != PoliticalAction::Hearing && action != PoliticalAction::Negotiate)
        return Result::Invalid;
    if (!presidential && (federal ? congressMonth : houseMonth) < 0)
        return Result::PendingEvent;
    auto& choice = presidential ? agenda.president : agenda.parliament;
    if (choice != PoliticalAction::None)
        return Result::Locked;

    choice = action;
    const bool publicHearing = agenda.president == PoliticalAction::Address
        && agenda.parliament == PoliticalAction::Hearing;
    const bool negotiated = agenda.president == PoliticalAction::Consult
        && agenda.parliament == PoliticalAction::Negotiate;
    const int outreach = action == PoliticalAction::Address ? 3 : action == PoliticalAction::Hearing ? 2 : 1;
    agenda.approval = std::min(100, agenda.approval + outreach + (publicHearing ? 2 : 0));
    if (negotiated)
        mandate = std::min(15, mandate + 2);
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

int Campaign::districtHouseSeats(int region) const
{
    if (region < 0 || region >= regionCount)
        return 0;
    return legislature_.population[region] / citizensPerHouseSeat;
}

Election Campaign::forecastHouse() const
{
    Election result;
    std::array<Parties, regionCount> supportByRegion{};
    for (int i = 0; i < regionCount; ++i) {
        auto& weights = supportByRegion[i];
        for (int p = 0; p < partyCount; ++p)
            weights[p] = baseline[i][p] * 100;
        // Mobilization grows a party's existing local base proportionally.
        weights[player] += baseline[i][player] * (regionalEffort_[i] + mandate);
        const auto ballots = apportion(weights, legislature_.population[i] / 10000);
        for (int p = 0; p < partyCount; ++p)
            result.votes[p] += ballots[p];
    }
    const int allVotes = total(result.votes);
    for (int i = 0; i < regionCount; ++i) {
        auto eligible = supportByRegion[i];
        for (int p = 0; p < partyCount; ++p) {
            if (!reachesRepublicAdmission(result.votes[p], allVotes))
                eligible[p] = 0;
        }
        result.regionSeats[i] = apportion(eligible, districtHouseSeats(i));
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

Result Campaign::electHouse(int referendumYes)
{
    const bool regular = month >= houseDue;
    if (houseMonth == month || (!regular && month < federalDue))
        return Result::TooSoon;
    if (referendumYes < 0 || referendumYes > 100)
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
    seatHouse(forecastHouse(), houseMonth < 0 || bound);
    return Result::Done;
}

Parties Campaign::forecastFederalDelegation(int state) const
{
    if (state == 0)
        return houseMonth == month ? election.house : forecastHouse().house;
    if (state < 1 || state > otherStateCount)
        return {};
    if (otherHouseMonth == month)
        return electedOtherHouses_[state - 1];
    return apportion(federalPartyBaseline, legislature_.otherHouseSeats[state - 1]);
}

Parties Campaign::federalDelegation(int state) const
{
    if (congressMonth < 0 || state < 0 || state > otherStateCount)
        return {};
    return state == 0 ? federalHouse : federalOtherHouses_[state - 1];
}

Result Campaign::electOtherHouses(const StateVoteWeights* weights)
{
    if (month < federalDue || otherHouseMonth == month)
        return Result::TooSoon;
    auto seats = electedOtherHouses_;
    for (int i = 0; i < otherStateCount; ++i) {
        const auto& support = weights ? (*weights)[i] : federalPartyBaseline;
        if (std::any_of(support.cbegin(), support.cend(), [](int share) { return share < 0 || share > 100; })
            || total(support) != 100)
            return Result::Invalid;
        seats[i] = apportion(support, legislature_.otherHouseSeats[i]);
    }
    electedOtherHouses_ = seats;
    otherHouseMonth = month;
    return Result::Done;
}

Result Campaign::renewCongress()
{
    if (month < federalDue)
        return Result::TooSoon;
    if (houseMonth != month || otherHouseMonth != month)
        return Result::PendingEvent;
    federalHouse = election.house;
    federalOtherHouses_ = electedOtherHouses_;
    congressMonth = month;
    federalDue = month + 48;
    federalCredit_ = false;
    return Result::Done;
}

PresidentialRace Campaign::previewPresident(int transferToLeader, int federalLean, const Parties& candidates) const
{
    PresidentialRace race;
    if (houseMonth < 0 || transferToLeader < 0 || transferToLeader > 100 || federalLean < 0 || federalLean >= partyCount)
        return race;
    for (int party = 0; party < partyCount; ++party) {
        if (candidateParty(candidates[party]) != party)
            return race;
    }
    race.valid = true;
    Parties votes = election.votes;
    if (nextMode == Mode::Direct) {
        // A compact turnout model for the temporary voters from the other eight states.
        const auto external = apportion(federalPartyBaseline, 3600);
        for (int p = 0; p < partyCount; ++p)
            votes[p] += external[p];
        votes[federalLean] += 1600;
    } else {
        votes = senate();
        for (int p = 0; p < partyCount; ++p)
            votes[p] += election.house[p];
        for (const auto& region : election.regionSeats) {
            const auto delegates = apportion(region, 12);
            for (int p = 0; p < partyCount; ++p)
                votes[p] += delegates[p];
        }
        for (const auto& delegation : presidentialDelegations) {
            for (int p = 0; p < partyCount; ++p)
                votes[p] += delegation[p];
        }
    }
    const int incumbentParty = candidateParty(president);
    if (nextMode == Mode::Direct && incumbentParty >= 0) {
        const int approvalShift = agendas_[false].approval + agendas_[true].approval - 100;
        votes[incumbentParty] = static_cast<int>(votes[incumbentParty] * (1000LL + 2 * approvalShift) / 1000);
    }
    if (consecutiveTerms >= 2 && incumbentParty >= 0 && candidates[incumbentParty] == president)
        votes[incumbentParty] = 0;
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
    Parties order{};
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [votes](int left, int right) { return votes[left] > votes[right]; });
    if (votes[order[1]] == votes[order[2]])
        return race;
    race.finalistA = order[0];
    race.finalistB = order[1];
    const int available = total(votes) - votes[order[0]] - votes[order[1]];
    const int transfer = (available * transferToLeader + 50) / 100;
    race.finalA = votes[order[0]] + transfer;
    race.finalB = votes[order[1]] + available - transfer;
    if (race.finalA != race.finalB)
        race.winner = race.finalA > race.finalB ? race.finalistA : race.finalistB;
    return race;
}

Result Campaign::electPresident(int transferToLeader, int federalLean, const Parties& candidates)
{
    if (month < presidentDue)
        return Result::TooSoon;
    const auto race = previewPresident(transferToLeader, federalLean, candidates);
    if (!race.valid)
        return Result::Invalid;
    if (race.winner < 0)
        return Result::NoMajority;
    const int elected = candidates[race.winner];
    consecutiveTerms = elected == president ? consecutiveTerms + 1 : 1;
    president = elected;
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
    const int party = candidateParty(candidate);
    if (!blocValid(partyMask) || !contains(partyMask, party))
        return Result::Invalid;
    const int partners = partyMask & ~(1 << party);
    if (concessions < 0 || (concessions & ~allParties) || (concessions & partners) != partners
        || support(onePerParty, concessions) > 2)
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
    if (currentMode == Mode::Assembly && (!contains(partyMask, candidateParty(successor)) || successor == premier))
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

Result Campaign::earlyElection(int daysWithoutReplacement)
{
    if (houseMonth < 0 || month < houseMonth + 12 || month >= houseDue || month >= federalDue)
        return Result::TooSoon;
    const bool joint = currentMode == Mode::Assembly && senateChoice == SenateChoice::Joint;
    const bool cabinetDeadlock = currentMode == Mode::Assembly && premier < 0;
    if ((!confidenceLost && !cabinetDeadlock) || nominee >= 0 || daysWithoutReplacement < 21)
        return Result::Locked;
    seatHouse(forecastHouse(), joint);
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

BillStatus Campaign::stateBill(BillKind kind, int houseBloc, int senateBloc, bool houseReconsider) const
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
    return BillStatus::Passed;
}

bool Campaign::maintainsStateBill(BillKind kind, int houseBloc, int senateBloc) const
{
    const auto upper = senate();
    return law::passes(support(election.house, houseBloc), total(election.house), law::Threshold::Half)
        && (kind == BillKind::Budget
            || law::passes(support(upper, senateBloc), total(upper), law::Threshold::Half));
}

void Campaign::recordStateBill(BillKind kind, bool supportedByPlayer)
{
    const int bit = 1 << static_cast<int>(kind);
    if (!(enactedKinds_ & bit) && supportedByPlayer) {
        enactedKinds_ |= bit;
        mandate = std::min(15, mandate + 2);
    }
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
    out << "6 " << month << ' ' << houseDue << ' ' << federalDue << ' ' << presidentDue << ' '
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
    out << ' ' << otherHouseMonth;
    for (const auto& electionResult : electedOtherHouses_)
        write(electionResult);
    for (const auto& delegation : federalOtherHouses_)
        write(delegation);
    out << ' ' << dayInMonth_;
    for (const auto& agenda : agendas_)
        out << ' ' << agenda.approval << ' ' << static_cast<int>(agenda.president) << ' '
            << static_cast<int>(agenda.parliament);
    return out.str();
}

bool Campaign::decode(const std::string& input)
{
    Campaign copy(legislature_);
    std::istringstream in(input);
    int version, mode, next, senate;
    if (!(in >> version) || version < 2 || version > 6)
        return false;
    in >> copy.month >> copy.houseDue >> copy.federalDue >> copy.presidentDue
       >> copy.houseMonth >> copy.congressMonth >> copy.points >> copy.player >> copy.president
       >> copy.consecutiveTerms >> copy.premier >> copy.caretaker >> copy.coalition >> copy.mandate
       >> copy.referendum >> copy.refusedAppointments >> copy.nominee >> copy.nominationBloc
       >> copy.senateChoiceDay >> copy.confidenceLost >> copy.termReferendumHeld >> mode >> next >> senate
       >> copy.enactedKinds_ >> copy.federalCredit_;
    const auto read = [&in](auto& values) { for (int& value : values) in >> value; };
    read(copy.regionalEffort_);
    const auto readParties = [&](Parties& values) {
        if (version >= 3) {
            read(values);
            return true;
        }
        std::array<int, previousParties.size()> previous{};
        read(previous);
        values = {};
        for (size_t i = 0; i < previous.size(); ++i) {
            if (previous[i] < 0 || previous[i] > 55000)
                return false;
            values[previousParties[i]] += previous[i];
        }
        return true;
    };
    if (!readParties(copy.election.votes) || !readParties(copy.election.house)
        || !readParties(copy.election.directSenate))
        return false;
    for (auto& seats : copy.election.regionSeats)
        if (!readParties(seats))
            return false;
    if (!readParties(copy.federalHouse) || !readParties(copy.indirectSenate) || !in)
        return false;
    if (version >= 4) {
        in >> copy.otherHouseMonth;
        for (auto& electionResult : copy.electedOtherHouses_)
            read(electionResult);
        for (auto& delegation : copy.federalOtherHouses_)
            read(delegation);
    }
    if (version >= 6) {
        if (!(in >> copy.dayInMonth_) || copy.dayInMonth_ < 0 || copy.dayInMonth_ >= daysPerMonth)
            return false;
        for (auto& agenda : copy.agendas_) {
            int presidentAction, parliamentAction;
            if (!(in >> agenda.approval >> presidentAction >> parliamentAction)
                || agenda.approval < 0 || agenda.approval > 100
                || (presidentAction != 0 && (presidentAction < 1 || presidentAction > 2))
                || (parliamentAction != 0 && (parliamentAction < 3 || parliamentAction > 4)))
                return false;
            agenda.president = static_cast<PoliticalAction>(presidentAction);
            agenda.parliament = static_cast<PoliticalAction>(parliamentAction);
        }
    }
    if (version == 2) {
        for (int* party : {&copy.player, &copy.president, &copy.premier, &copy.caretaker, &copy.nominee}) {
            if (*party < -1 || *party >= static_cast<int>(previousParties.size()))
                return false;
            if (*party >= 0)
                *party = previousParties[*party];
        }
        for (int* mask : {&copy.coalition, &copy.nominationBloc}) {
            if (*mask < 0 || *mask >= (1 << previousParties.size()))
                return false;
            int remapped = 0;
            for (size_t i = 0; i < previousParties.size(); ++i)
                if (*mask & (1 << i))
                    remapped |= 1 << previousParties[i];
            *mask = remapped;
        }
    }
    const auto bounds = [](const auto& values, int limit) {
        return std::all_of(values.begin(), values.end(), [limit](int value) { return value >= 0 && value <= limit; });
    };
    if (!in || mode < 0 || mode > 1 || next < 0 || next > 1 || senate < 0 || senate > 2
        || !partyValid(copy.player) || candidateParty(copy.president) < 0 || copy.month < 0 || copy.month > lastCampaignMonth
        || copy.houseDue < copy.month || copy.federalDue < copy.month || copy.presidentDue < copy.month
        || copy.otherHouseMonth < -1 || copy.otherHouseMonth > copy.month
        || copy.points < 0 || copy.points > 8 || copy.referendum < 0 || copy.referendum > 100
        || copy.mandate < 0 || copy.mandate > 15 || copy.consecutiveTerms < 1 || copy.consecutiveTerms > 2
        || copy.coalition < 0 || copy.coalition > allParties
        || copy.nominationBloc < 0 || copy.nominationBloc > allParties
        || copy.enactedKinds_ < 0 || copy.enactedKinds_ > 7
        || !bounds(copy.regionalEffort_, 64) || !bounds(copy.election.votes, std::numeric_limits<int>::max() / partyCount)
        || !bounds(copy.election.house, version < 4 ? 400 : 100000)
        || !bounds(copy.federalHouse, version < 4 ? 96 : 100000)
        || !bounds(copy.election.directSenate, 56) || !bounds(copy.indirectSenate, 56)
        || (candidateParty(copy.premier) < 0 && copy.premier != -1) || (candidateParty(copy.nominee) < 0 && copy.nominee != -1)
        || (candidateParty(copy.caretaker) < 0 && copy.caretaker != -1))
        return false;
    for (const auto& seats : copy.election.regionSeats) {
        if (!bounds(seats, version < 4 ? 400 : 100000))
            return false;
    }
    for (int i = 0; i < otherStateCount; ++i) {
        if (!bounds(copy.federalOtherHouses_[i], 100000) || !bounds(copy.electedOtherHouses_[i], 100000))
            return false;
    }
    if (version == 2) {
        // Translate the retired party roster without losing the seats or dates on file.
        const auto continueStateChamber = [](Parties& seats) {
            if (!seats[socialistParty])
                return;
            const int filled = total(seats);
            seats[socialistParty] = 0;
            if (total(seats) == 0)
                seats = {federalPartyBaseline[0], federalPartyBaseline[1], 0};
            seats = apportion(seats, filled);
        };
        for (auto& seats : copy.election.regionSeats)
            continueStateChamber(seats);
        continueStateChamber(copy.election.directSenate);
        continueStateChamber(copy.indirectSenate);
        continueStateChamber(copy.federalHouse);
    }
    if (copy.houseMonth < 0)
        copy.election = copy.forecastHouse();

    if (version < 4) {
        if (copy.houseMonth >= 0) {
            const auto forecast = copy.forecastHouse();
            copy.election.house = {};
            for (int i = 0; i < regionCount; ++i) {
                auto& seats = copy.election.regionSeats[i];
                seats = total(seats) > 0 ? apportion(seats, copy.districtHouseSeats(i)) : forecast.regionSeats[i];
                for (int p = 0; p < partyCount; ++p)
                    copy.election.house[p] += seats[p];
            }
        }
        if (copy.congressMonth >= 0) {
            copy.federalHouse = copy.houseMonth == copy.congressMonth
                ? copy.election.house : apportion(copy.federalHouse, total(copy.election.house));
            for (int i = 0; i < otherStateCount; ++i)
                copy.electedOtherHouses_[i] = copy.federalOtherHouses_[i] = copy.forecastFederalDelegation(i + 1);
            copy.otherHouseMonth = copy.congressMonth;
        }
    }
    copy.currentMode = static_cast<Mode>(mode);
    copy.nextMode = static_cast<Mode>(next);
    copy.senateChoice = static_cast<SenateChoice>(senate);
    *this = copy;
    return true;
}

} // namespace sim
