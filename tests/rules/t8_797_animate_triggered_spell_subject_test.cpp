// t8-797: an Animate whose `Defined$ TriggeredCard[LKICopy]` names the spell a SpellCast trigger is about. The spell
// is on the stack; the buff is kept on it and follows it onto the battlefield. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList faceReasons(const QString &text)
{
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

QString spellTrigger(const char *form, const char *animate)
{
    return QStringLiteral(
               "Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | Execute$ TrigAnimate | "
               "TriggerZones$ Battlefield\n"
               "SVar:TrigAnimate:DB$ Animate | Defined$ ") +
           QString::fromLatin1(form) + QStringLiteral(" | ") + QString::fromLatin1(animate) + QLatin1Char('\n');
}
} // namespace

TEST(T8_797AnimateTriggeredSpellSubject, LkiCopyOfCastSpellIsSupported)
{
    const QStringList reasons = faceReasons(spellTrigger("TriggeredCardLKICopy", "Keywords$ Haste"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_797AnimateTriggeredSpellSubject, TriggeredCardOfCastSpellIsSupported)
{
    const QStringList reasons = faceReasons(spellTrigger("TriggeredCard", "Keywords$ Flying | Duration$ Permanent"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_797AnimateTriggeredSpellSubject, NonSpellTriggerStillNeedsTheCard)
{
    // A trigger that names no card still refuses the form.
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                       "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigAnimate | TriggerZones$ Battlefield\n"
                       "SVar:TrigAnimate:DB$ Animate | Defined$ TriggeredCard | Keywords$ Haste\n");
    EXPECT_TRUE(faceReasons(text).contains(QStringLiteral("defined:Animate.TriggeredCard")));
}

TEST(T8_797AnimateTriggeredSpellSubject, GrantedSunburstStaysManual)
{
    // The server applies Sunburst's counters only from a printed keyword, so a granted one is refused.
    const QStringList reasons = faceReasons(spellTrigger("TriggeredCardLKICopy", "Keywords$ Sunburst"));
    EXPECT_FALSE(reasons.isEmpty());
}
