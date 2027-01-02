#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace law {

enum class Threshold { Half, Majority, TwoThirds, OneThird, OverTwoThirds, ThreeQuarters, FourSevenths, FiveSevenths };
int requiredVotes(int total, Threshold threshold);
bool passes(int yes, int total, Threshold threshold);

enum class BillKind { FederalExclusive, CouncilConsent };
enum class Stage {
    Congress, Council, CongressOverride, President, Reconsideration,
    MandatoryPublication, Published, Closed
};
enum class Error { None, InvalidDay, InvalidCount, TooEarly, TooLate, MissingText, WrongStage };

struct Vote {
    int yes = 0;
    int total = 0;
    bool valid() const;
    bool reaches(Threshold threshold) const;
};

class FederalBill {
public:
    explicit FederalBill(BillKind kind) : kind_(kind) {}

    static std::optional<FederalBill> restore(BillKind kind, Stage stage, int lastDay);
    BillKind kind() const { return kind_; }
    Stage stage() const { return stage_; }
    int lastDay() const { return lastDay_; }
    int deadline() const;
    bool inForce() const;
    Error congress(int day, Vote vote);
    Error council(int day, Vote vote, bool sameTextOrObjection);
    Error president(int day, bool veto, bool givesReasons);
    Error reconsider(int day, Vote congress, Vote council, bool sameText);

private:
    Error checkDay(int day) const;
    void advance(Stage stage, int day);

    BillKind kind_;
    Stage stage_ = Stage::Congress;
    int lastDay_ = 0;
};

struct RankedBallot {
    int weight;
    std::vector<int> ranking;
};
struct RankedRound {
    std::vector<int> counts;
    int activeVotes;
    int eliminated = -1;
};
struct RankedResult {
    std::vector<RankedRound> rounds;
    int winner = -1;
    bool valid = true;
};
RankedResult rankedRunoff(int candidates, const std::vector<RankedBallot>& ballots);

} // namespace law
