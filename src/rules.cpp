#include "rules.h"

#include <algorithm>
#include <limits>

namespace law {

int requiredVotes(int total, Threshold threshold)
{
    if (total <= 0)
        return 0;
    const std::int64_t n = total;
    switch (threshold) {
    case Threshold::Half: return (n + 1) / 2;
    case Threshold::Majority: return n / 2 + 1;
    case Threshold::TwoThirds: return (2 * n + 2) / 3;
    case Threshold::OneThird: return (n + 2) / 3;
    case Threshold::OverTwoThirds: return 2 * n / 3 + 1;
    case Threshold::ThreeQuarters: return (3 * n + 3) / 4;
    case Threshold::FourSevenths: return (4 * n + 6) / 7;
    case Threshold::FiveSevenths: return (5 * n + 6) / 7;
    }
    return 0;
}

bool Vote::valid() const
{
    return total > 0 && yes >= 0 && yes <= total;
}

bool Vote::reaches(Threshold threshold) const
{
    return valid() && yes >= requiredVotes(total, threshold);
}

bool passes(int yes, int total, Threshold threshold)
{
    return Vote{yes, total}.reaches(threshold);
}

std::optional<FederalBill> FederalBill::restore(BillKind kind, Stage stage, int lastDay)
{
    if ((kind != BillKind::FederalExclusive && kind != BillKind::CouncilConsent)
        || stage < Stage::Congress || stage > Stage::Closed || lastDay < 0 || lastDay > 1000000
        || (stage == Stage::Congress && lastDay != 0)
        || (stage == Stage::CongressOverride && kind != BillKind::FederalExclusive))
        return std::nullopt;
    FederalBill bill(kind);
    bill.advance(stage, lastDay);
    return bill;
}

Error FederalBill::checkDay(int day) const
{
    return day < lastDay_ || day > 1000000 ? Error::InvalidDay : Error::None;
}

void FederalBill::advance(Stage stage, int day)
{
    stage_ = stage;
    lastDay_ = day;
}

int FederalBill::deadline() const
{
    if (stage_ == Stage::Council && kind_ == BillKind::FederalExclusive)
        return lastDay_ + 30;
    if (stage_ == Stage::President)
        return lastDay_ + 10;
    if (stage_ == Stage::MandatoryPublication)
        return lastDay_ + 5;
    return -1;
}

bool FederalBill::inForce() const
{
    return stage_ == Stage::MandatoryPublication || stage_ == Stage::Published;
}

Error FederalBill::congress(int day, Vote vote)
{
    if (stage_ != Stage::Congress && stage_ != Stage::CongressOverride)
        return Error::WrongStage;
    if (auto error = checkDay(day); error != Error::None)
        return error;
    if (!vote.valid())
        return Error::InvalidCount;
    const Stage next = stage_ == Stage::Congress ? Stage::Council : Stage::President;
    advance(vote.reaches(Threshold::Majority) ? next : Stage::Closed, day);
    return Error::None;
}

Error FederalBill::council(int day, Vote vote, bool sameTextOrObjection)
{
    if (stage_ != Stage::Council)
        return Error::WrongStage;
    if (auto error = checkDay(day); error != Error::None)
        return error;
    if (kind_ == BillKind::CouncilConsent) {
        if (!vote.valid())
            return Error::InvalidCount;
        if (!sameTextOrObjection)
            return Error::MissingText;
        advance(vote.reaches(Threshold::Majority) ? Stage::President : Stage::Closed, day);
    } else {
        const int limit = deadline();
        if (sameTextOrObjection) {
            if (day > limit)
                return Error::TooLate;
            advance(Stage::CongressOverride, day);
        } else {
            if (day <= limit)
                return Error::TooEarly;
            advance(Stage::President, day);
        }
    }
    return Error::None;
}

Error FederalBill::president(int day, bool veto, bool givesReasons)
{
    if (stage_ != Stage::President && stage_ != Stage::MandatoryPublication)
        return Error::WrongStage;
    if (auto error = checkDay(day); error != Error::None)
        return error;
    if (veto) {
        if (stage_ != Stage::President)
            return Error::WrongStage;
        if (day > deadline())
            return Error::TooLate;
        if (!givesReasons)
            return Error::MissingText;
        advance(Stage::Reconsideration, day);
    } else {
        advance(Stage::Published, day);
    }
    return Error::None;
}

Error FederalBill::reconsider(int day, Vote congress, Vote council, bool sameText)
{
    if (stage_ != Stage::Reconsideration)
        return Error::WrongStage;
    if (auto error = checkDay(day); error != Error::None)
        return error;
    const bool consent = kind_ == BillKind::CouncilConsent;
    if (!congress.valid() || (consent && !council.valid()))
        return Error::InvalidCount;
    if (consent && !sameText)
        return Error::MissingText;
    const bool overruled = congress.reaches(Threshold::TwoThirds)
        && (!consent || council.reaches(Threshold::TwoThirds));
    advance(overruled ? Stage::MandatoryPublication : Stage::Closed, day);
    return Error::None;
}

RankedResult rankedRunoff(int candidates, const std::vector<RankedBallot>& ballots)
{
    RankedResult result;
    if (candidates < 2 || candidates > 64)
        return {{}, -1, false};
    std::int64_t ballotCount = 0;
    for (const auto& ballot : ballots) {
        if (ballot.weight < 1 || ballot.ranking.empty())
            return {{}, -1, false};
        ballotCount += ballot.weight;
        if (ballotCount > std::numeric_limits<int>::max())
            return {{}, -1, false};
        std::vector<bool> seen(candidates, false);
        for (const int candidate : ballot.ranking) {
            if (candidate < 0 || candidate >= candidates || seen[candidate])
                return {{}, -1, false};
            seen[candidate] = true;
        }
    }

    std::vector<bool> active(candidates, true);
    while (true) {
        RankedRound round{std::vector<int>(candidates, 0), 0};
        for (const auto& ballot : ballots) {
            const auto firstActive = std::find_if(ballot.ranking.begin(), ballot.ranking.end(),
                [&active](int candidate) { return active[candidate]; });
            if (firstActive == ballot.ranking.end())
                continue;
            round.counts[*firstActive] += ballot.weight;
            round.activeVotes += ballot.weight;
        }
        int lowest = -1;
        bool bottomTie = false;
        for (int i = 0; i < candidates; ++i) {
            if (!active[i])
                continue;
            if (passes(round.counts[i], round.activeVotes, Threshold::Majority)) {
                result.winner = i;
                break;
            }
            if (lowest == -1 || round.counts[i] < round.counts[lowest]) {
                lowest = i;
                bottomTie = false;
            } else if (round.counts[i] == round.counts[lowest]) {
                bottomTie = true;
            }
        }
        const bool finished = result.winner != -1 || bottomTie || round.activeVotes == 0;
        if (!finished) {
            round.eliminated = lowest;
            active[lowest] = false;
        }
        result.rounds.push_back(round);
        if (finished)
            return result;
    }
}

} // namespace law
