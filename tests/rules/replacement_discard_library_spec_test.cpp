// Optional Moved replacement: discarded card may go to the top of the library.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
const char *kPutOnTop = "DB$ ChangeZone | Origin$ All | Destination$ Library | NoShuffle$ True | Defined$ ReplacedCard";

CardFace face(const QString &line, const QString &svar = QString::fromLatin1(kPutOnTop))
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("Top", svar);
    return f;
}

ReplacementSpec parse(const CardFace &f)
{
    return ReplacementSpec::parse(f, f.replacements[0]);
}

const char *kLine = "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | "
                    "Discard$ True | EffectOnly$ True | Optional$ True | ReplaceWith$ Top";
} // namespace

TEST(ReplacementDiscardLibrarySpecTest, OptionalEffectDiscardToTopIsARedirect)
{
    const ReplacementSpec s = parse(face(QString::fromLatin1(kLine)));
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << s.redirect.reasons.join(",").toStdString();
    EXPECT_TRUE(s.redirect.supported());
    EXPECT_TRUE(s.redirect.optional);
    EXPECT_TRUE(s.redirect.effectDiscardOnly);
    EXPECT_EQ(s.redirect.newDestination, QStringLiteral("Library"));
    EXPECT_EQ(s.redirect.libraryPosition, 0);
    EXPECT_FALSE(s.redirect.selfOnly);
}

TEST(ReplacementDiscardLibrarySpecTest, OrdinaryRedirectsAreNotOptionalOrDiscardOnly)
{
    const ReplacementSpec s = parse(face("Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | "
                                         "Destination$ Graveyard | ReplaceWith$ Top"));
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_FALSE(s.redirect.optional);
    EXPECT_FALSE(s.redirect.effectDiscardOnly);
}

TEST(ReplacementDiscardLibrarySpecTest, OtherShapesStayManual)
{
    const QStringList manual = {
        // mandatory discard replacement
        "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | Discard$ True | "
        "EffectOnly$ True | ReplaceWith$ Top",
        // cost discards too (no EffectOnly)
        "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | Discard$ True | "
        "Optional$ True | ReplaceWith$ Top",
        // optional but not a discard
        "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | "
        "Optional$ True | ReplaceWith$ Top",
        // Discard$ False
        "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | Discard$ False | "
        "EffectOnly$ True | Optional$ True | ReplaceWith$ Top",
    };
    for (const QString &line : manual) {
        const ReplacementSpec s = parse(face(line));
        EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << line.toStdString();
    }
}

TEST(ReplacementDiscardLibrarySpecTest, OptionalToAnotherZoneOrBottomStaysManual)
{
    for (const char *body : {"DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard",
                             "DB$ ChangeZone | Origin$ All | Destination$ Hand | Defined$ ReplacedCard",
                             "DB$ ChangeZone | Origin$ All | Destination$ Library | LibraryPosition$ -1 | "
                             "Defined$ ReplacedCard",
                             "DB$ ChangeZone | Origin$ All | Destination$ Library | NoShuffle$ False | "
                             "Defined$ ReplacedCard"}) {
        EXPECT_EQ(parse(face(QString::fromLatin1(kLine), QString::fromLatin1(body))).kind,
                  ReplacementSpec::Unsupported)
            << body;
    }
}
