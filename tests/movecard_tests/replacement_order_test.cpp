/** @file replacement_order_test.cpp
 *  @brief F2-1: the replacement-order search (effects/replacement_order.h) on a toy event, with no cards or server.
 *  @ingroup Tests
 */

#include "game/effects/replacement_order.h"

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using namespace effectsupport;

struct Event
{
    int n = 0;
    QString zone = QStringLiteral("graveyard");
};

struct Line
{
    QString op; ///< "add1", "double", "exile", "toHand", "unknown"
    int rankClass = 5;
    QString kind() const
    {
        return op;
    }
};

Applicability appliesTo(const Event &e, const Line &l)
{
    if (l.op == QLatin1String("add1")) {
        return Applicability::Yes;
    }
    if (l.op == QLatin1String("double")) {
        return e.n > 0 ? Applicability::Yes : Applicability::No;
    }
    if (l.op == QLatin1String("exile")) {
        return e.zone != QLatin1String("exile") ? Applicability::Yes : Applicability::No;
    }
    if (l.op == QLatin1String("toHand")) {
        return e.zone == QLatin1String("graveyard") ? Applicability::Yes : Applicability::No;
    }
    return Applicability::Unknown;
}

Event applyTo(const Event &e, const Line &l)
{
    Event next = e;
    if (l.op == QLatin1String("add1")) {
        next.n += 1;
    } else if (l.op == QLatin1String("double")) {
        next.n *= 2;
    } else if (l.op == QLatin1String("exile")) {
        next.zone = QStringLiteral("exile");
    } else if (l.op == QLatin1String("toHand")) {
        next.zone = QStringLiteral("hand");
    }
    return next;
}

OrderResult<Event> run(const Event &start, const QList<Line> &lines, int maxStates = MAX_ORDER_STATES)
{
    return orderReplacements(
        start, lines, appliesTo, applyTo, [](const Event &a, const Event &b) { return a.zone == b.zone && a.n >= b.n; },
        [](const Event &e) { return QStringLiteral("%1/%2").arg(e.zone).arg(e.n); },
        [](const Line &l) { return l.kind(); }, maxStates);
}

TEST(ReplacementOrder, NoLinesKeepsTheEvent)
{
    const auto r = run({3, QStringLiteral("hand")}, {});
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.n, 3);
}

TEST(ReplacementOrder, EachLineAppliesOnce)
{
    const auto r = run({}, {{QStringLiteral("add1")}});
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.n, 1); // not offered again after it has applied
}

TEST(ReplacementOrder, LineThatStopsApplyingIsDropped)
{
    // "exile it instead" removes the "graveyard to hand" line's reason to apply; both orders end in exile.
    const auto r = run({}, {{QStringLiteral("toHand")}, {QStringLiteral("exile")}});
    // Hand first, then exile: exile. Exile first: toHand no longer applies: exile.
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.zone, QStringLiteral("exile"));
}

TEST(ReplacementOrder, LineThatStartsApplyingIsUsed)
{
    // "Double" does not apply to 0, but does once "add 1" has run: (0+1)*2 = 2 is the best of {2, 1}.
    const auto r = run({}, {{QStringLiteral("double")}, {QStringLiteral("add1")}});
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.n, 2);
}

TEST(ReplacementOrder, BestResultIsUnique)
{
    // Start 1: add then double = 4, double then add = 3.
    const auto r = run({1, QStringLiteral("hand")}, {{QStringLiteral("double")}, {QStringLiteral("add1")}});
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.n, 4);
}

TEST(ReplacementOrder, IncomparableResultsAreAChoice)
{
    // Moving to hand and exiling it instead give different zones: no result is at least as good as the other.
    Event start;
    const auto r = run(start, {{QStringLiteral("exile")}, {QStringLiteral("toHand")}, {QStringLiteral("add1")}});
    // exile (toHand drops) or toHand (exile then applies): both end in exile; add1 always. Equal: unique.
    EXPECT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    // A line that only a different order reaches: toHand while in the graveyard, exile otherwise, no overlap.
    struct Toy
    {
        int rankClass = 5;
        QString k;
    };
    const auto choice = orderReplacements(
        0, QList<Toy>{{5, QStringLiteral("a")}, {5, QStringLiteral("b")}},
        [](int, const Toy &) { return Applicability::Yes; },
        [](int s, const Toy &t) { return s == 0 ? (t.k == QLatin1String("a") ? 1 : 2) : s; },
        [](int a, int b) { return a == b; }, [](int s) { return QString::number(s); },
        [](const Toy &t) { return t.k; });
    ASSERT_EQ(choice.kind, OrderResult<int>::Kind::Choice);
    EXPECT_EQ(choice.states.size(), 2);
}

TEST(ReplacementOrder, UnknownStopsTheSearch)
{
    const auto r = run({}, {{QStringLiteral("add1")}, {QStringLiteral("unknown")}});
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unknown);
    EXPECT_EQ(r.unknownLine, 1);
}

TEST(ReplacementOrder, ManyEqualLinesStayCheap)
{
    QList<Line> lines;
    for (int i = 0; i < 12; ++i) {
        lines.append({QStringLiteral("double")});
    }
    const auto r = run({1, QStringLiteral("hand")}, lines, 100);
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.n, 4096);
}

TEST(ReplacementOrder, TooManyStatesStopTheSearch)
{
    QList<Line> lines;
    for (int i = 0; i < 12; ++i) {
        lines.append({QStringLiteral("add1")});
        lines.append({QStringLiteral("double")});
    }
    const auto r = run({1, QStringLiteral("hand")}, lines, 5);
    EXPECT_EQ(r.kind, OrderResult<Event>::Kind::TooMany);
}

TEST(ReplacementOrder, LowerClassGoesFirst)
{
    // Class 1 "add1" must run before the class 5 "double": (1+1)*2 = 4, never 1*2+1 = 3.
    QList<Line> lines = {{QStringLiteral("double"), 5}, {QStringLiteral("add1"), 1}};
    const auto r = run({1, QStringLiteral("hand")}, lines);
    ASSERT_EQ(r.kind, OrderResult<Event>::Kind::Unique);
    EXPECT_EQ(r.state.n, 4);
    // Lowest-class-first also decides a result no search of both orders would: toward the worse (3 < 4) it can't go.
    const auto both = run({1, QStringLiteral("hand")}, {{QStringLiteral("double"), 1}, {QStringLiteral("add1"), 5}});
    EXPECT_EQ(both.state.n, 3);
}

} // namespace
