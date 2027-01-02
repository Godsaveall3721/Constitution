#pragma once

#include <array>
#include <string>

namespace sim {

constexpr int partyCount = 3;
constexpr int regionCount = 8;
constexpr int otherStateCount = 8;
constexpr int candidateCount = 15;
constexpr int daysPerMonth = 30;
constexpr int lastCampaignMonth = 1000000;
constexpr int lastCampaignDay = (lastCampaignMonth + 1) * daysPerMonth - 1;
using Parties = std::array<int, partyCount>;
using Regions = std::array<int, regionCount>;
using OtherStates = std::array<int, otherStateCount>;
using StateVoteWeights = std::array<Parties, otherStateCount>;
inline constexpr Parties defaultCandidates{0, 1, 2};
constexpr int candidateParty(int candidate)
{
    return candidate >= 0 && candidate < candidateCount ? candidate % partyCount : -1;
}
inline constexpr Parties federalPartyBaseline{62, 30, 8};
inline constexpr int socialistParty = 2;
inline constexpr int republicAdmissionPercent = 10;
inline constexpr int citizensPerHouseSeat = 450000;

struct LegislatureConfig {
    Regions population{};
    OtherStates otherHouseSeats{};
};

enum class Scenario { Direct, Coexistence, Assembly };
enum class Mode { Direct, Assembly };
enum class SenateChoice { Pending, HouseOnly, Joint };
enum class Result { Done, TooSoon, PendingEvent, NoPoints, NoMajority, Invalid, Locked };
enum class BillKind { Ordinary, IdenticalText, Budget };
enum class BillStatus { HouseRejected, SenateRejected, Reconsideration, Passed };
enum class PoliticalAction { None, Address, Consult, Hearing, Negotiate };

struct PoliticalAgenda {
    int approval = 50;
    PoliticalAction president = PoliticalAction::None;
    PoliticalAction parliament = PoliticalAction::None;
};

struct Election {
    Parties votes{};
    Parties house{};
    Parties directSenate{};
    std::array<Parties, regionCount> regionSeats{};
};

struct PresidentialRace {
    Parties first{};
    int finalistA = -1;
    int finalistB = -1;
    int finalA = 0;
    int finalB = 0;
    int winner = -1;
    bool runoff = false;
    bool valid = false;
};

int support(const Parties& chamber, int partyMask);
int total(const Parties& chamber);
Parties apportion(const Parties& weights, int seats);
bool reachesRepublicAdmission(int votes, int validVotes);

class Campaign {
public:
    explicit Campaign(LegislatureConfig config, Scenario scenario = Scenario::Assembly);
    void reset(Scenario scenario);

    int month = 0;
    int houseDue = 0;
    int federalDue = 0;
    int presidentDue = 12;
    int houseMonth = -1;
    int congressMonth = -1;
    int otherHouseMonth = -1;
    int points = 8;
    int player = 0;
    int president = 0;
    int consecutiveTerms = 1;
    int premier = -1;
    int caretaker = -1;
    int coalition = 0;
    int mandate = 0;
    int referendum = 42;
    int refusedAppointments = 0;
    int nominee = -1;
    int nominationBloc = 0;
    int senateChoiceDay = -1;
    bool confidenceLost = false;
    bool termReferendumHeld = false;
    Mode currentMode = Mode::Assembly;
    Mode nextMode = Mode::Assembly;
    SenateChoice senateChoice = SenateChoice::Pending;
    Election election;
    Parties federalHouse{};
    Parties indirectSenate{};

    int elapsedDay() const { return month * daysPerMonth + dayInMonth_; }
    int nextElectionDay() const;
    Result advance();
    Result advanceTo(int day);
    const PoliticalAgenda& agenda(bool federal) const { return agendas_[federal]; }
    Result politicalAction(bool federal, PoliticalAction action);
    Result campaignIn(int region);
    Election forecastHouse() const;
    int districtHouseSeats(int region) const;
    Result electHouse(int referendumYes);
    Result electOtherHouses(const StateVoteWeights* weights = nullptr);
    Result renewCongress();
    PresidentialRace previewPresident(int transferToLeader, int federalLean, const Parties& candidates = defaultCandidates) const;
    Result electPresident(int transferToLeader, int federalLean, const Parties& candidates = defaultCandidates);
    Result chooseSenate(bool takePart, int yes, int daysSinceOpening);
    Result nominatePremier(int candidate, int partyMask, int concessions);
    Result appointPremier(bool refuse);
    Result noConfidence(int successor, int partyMask, bool fromSenate);
    Result earlyElection(int daysWithoutReplacement);
    BillStatus stateBill(BillKind kind, int houseBloc, int senateBloc, bool houseReconsider) const;
    bool maintainsStateBill(BillKind kind, int houseBloc, int senateBloc) const;
    void recordStateBill(BillKind kind, bool supportedByPlayer);
    void recordFederalBill(bool passed);
    Parties senate() const;
    Parties federalDelegation(int state) const;
    Parties forecastFederalDelegation(int state) const;
    std::string encode() const;
    bool decode(const std::string& input);

private:
    void seatHouse(Election elected, bool refreshSenate);
    LegislatureConfig legislature_;
    std::array<Parties, otherStateCount> electedOtherHouses_{};
    std::array<Parties, otherStateCount> federalOtherHouses_{};
    Regions regionalEffort_{};
    int dayInMonth_ = 0;
    std::array<PoliticalAgenda, 2> agendas_{};
    int enactedKinds_ = 0;
    bool federalCredit_ = false;
};

} // namespace sim
