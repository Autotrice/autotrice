// T8-006-REPLACEMENT-BODIES-SMALLER-KEYS (part 3 of 3): the body allow-list is keyed by event (one row per event,
// not one reader per SVar name), and a refused run chain is labelled by the first body API that fails. Made-up cards
// only (Forge's syntax, no real card scripts).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
struct Parsed
{
    CardFace face;
    ReplacementSpec spec;
};

/// Parses @p line as the card's replacement and stores @p body under `Body` (the line's `ReplaceWith$`).
Parsed parseCard(const QString &line, const QString &body = QString())
{
    Parsed p;
    p.face.replacements.append(ScriptAbility::parse(line));
    if (!body.isEmpty()) {
        p.face.svars.insert(QStringLiteral("Body"), body);
    }
    p.spec = ReplacementSpec::parse(p.face, p.face.replacements[0]);
    return p;
}
} // namespace

TEST(T8_006ReplacementBodies, DrawEventRunsADrawBody)
{
    const Parsed p =
        parseCard("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "DB$ Draw | Defined$ You | NumCards$ 1");
    ASSERT_TRUE(p.spec.runChain() != nullptr);
    EXPECT_TRUE(p.spec.bodySupported(p.face)) << p.spec.reason().toStdString();
    EXPECT_EQ(p.spec.label, "Draw.Body");
}

TEST(T8_006ReplacementBodies, TheAllowListIsKeyedByEventNotByBody)
{
    // The same Draw body is the draw gate's on a Draw event and nothing at all on a Scry event: there is no
    // per-SVar reader, only the event's row.
    const Parsed scry =
        parseCard("Event$ Scry | ValidPlayer$ You | ReplaceWith$ Body", "DB$ Draw | Defined$ You | NumCards$ 1");
    ASSERT_TRUE(scry.spec.runChain() != nullptr);
    EXPECT_FALSE(scry.spec.bodySupported(scry.face));
    EXPECT_EQ(scry.spec.label, "Scry.Draw");
}

TEST(T8_006ReplacementBodies, DamageDoneRowRunsTheDamageChain)
{
    const Parsed p = parseCard("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | ReplaceWith$ Body",
                               "DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ 1");
    ASSERT_TRUE(p.spec.runChain() != nullptr);
    EXPECT_EQ(p.spec.damageBody().api, ReplacementSpec::DamageBody::Chain);
    EXPECT_TRUE(p.spec.bodySupported(p.face)) << p.spec.reason().toStdString();
}

TEST(T8_006ReplacementBodies, RefusalIsLabelledByTheFirstUnsupportedBodyApi)
{
    // Gift of Doom's shape: a TurnFaceUp line whose body attaches the card (the PutCounter body is read now, the
    // T8-412 turn-face-up counters). The label is the body API (the smaller key), not the SVar name.
    const Parsed p =
        parseCard("Event$ TurnFaceUp | ValidCard$ Card.Self | ActiveZones$ Battlefield | ReplaceWith$ Body",
                  "DB$ Attach | Defined$ Self");
    ASSERT_TRUE(p.spec.runChain() != nullptr);
    EXPECT_FALSE(p.spec.bodySupported(p.face));
    EXPECT_EQ(p.spec.firstUnsupportedBodyApi(p.face), "Attach");
    EXPECT_EQ(p.spec.label, "TurnFaceUp.Attach");
    EXPECT_EQ(p.spec.reason(), "replacement:TurnFaceUp.Attach");
}

TEST(T8_006ReplacementBodies, TheFirstFailingLinkIsFollowedThroughSubAbility)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body"));
    face.svars.insert("Body", "DB$ WinsGame | SubAbility$ Next");
    face.svars.insert("Next", "DB$ Attach | Defined$ Self");
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements[0]);
    ASSERT_TRUE(spec.runChain() != nullptr);
    EXPECT_FALSE(spec.bodySupported(face));
    EXPECT_EQ(spec.firstUnsupportedBodyApi(face), "Attach");
    EXPECT_EQ(spec.label, "Draw.Attach");
}

TEST(T8_006ReplacementBodies, AChainOutsideTheAllowListKeepsTheSVarLabel)
{
    // GenericChoice is on the draw row, so the failure is not the allow-list's: the SVar name is kept.
    const Parsed p =
        parseCard("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "DB$ GenericChoice | Choices$ OnlyOne");
    ASSERT_TRUE(p.spec.runChain() != nullptr);
    EXPECT_FALSE(p.spec.bodySupported(p.face));
    EXPECT_TRUE(p.spec.firstUnsupportedBodyApi(p.face).isEmpty());
    EXPECT_EQ(p.spec.label, "Draw.Body");
    // An event with no row takes no body at all (#2391), so there the body API is the reason.
    const Parsed untap =
        parseCard("Event$ Untap | ValidCard$ Card.Self | ReplaceWith$ Body", "DB$ GenericChoice | Choices$ OnlyOne");
    EXPECT_EQ(untap.spec.label, "Untap.GenericChoice");
}

TEST(T8_006ReplacementBodies, AMissingBodyKeepsTheSVarLabel)
{
    const Parsed p = parseCard("Event$ Scry | ReplaceWith$ Missing");
    EXPECT_FALSE(p.spec.runChain() != nullptr);
    EXPECT_EQ(p.spec.label, "Scry.Missing");
}

TEST(T8_006ReplacementBodies, NoReplaceWithKeepsTheEventLabel)
{
    const Parsed p = parseCard("Event$ Moved | ValidCard$ Card.Self");
    EXPECT_EQ(p.spec.label, "Moved");
}

TEST(T8_006ReplacementBodies, DrawGateKeysAreReadOnlyOnADrawLine)
{
    // The empty-library triple is the draw gate's: a malformed one leaves a Draw line without a run chain, while
    // another event's body is judged by its allow-list row alone.
    const QString triple = "IsPresent$ Card.YouOwn | PresentZone$ Graveyard | PresentCompare$ EQ0 | ";
    const Parsed draw =
        parseCard("Event$ Draw | " + triple + "ReplaceWith$ Body", "DB$ Draw | Defined$ You | NumCards$ 1");
    EXPECT_FALSE(draw.spec.runChain() != nullptr);
    const Parsed scry =
        parseCard("Event$ Scry | " + triple + "ReplaceWith$ Body", "DB$ Draw | Defined$ You | NumCards$ 1");
    ASSERT_TRUE(scry.spec.runChain() != nullptr);
    EXPECT_FALSE(scry.spec.runChain()->condition.conditional);
}

TEST(T8_006ReplacementBodies, ABodyApiOutsideTheDrawRowIsTheSmallerKey)
{
    const Parsed p = parseCard("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "DB$ MadeUpApi | Defined$ You");
    ASSERT_TRUE(p.spec.runChain() != nullptr);
    EXPECT_EQ(p.spec.firstUnsupportedBodyApi(p.face), "MadeUpApi");
    EXPECT_EQ(p.spec.label, "Draw.MadeUpApi");
}
