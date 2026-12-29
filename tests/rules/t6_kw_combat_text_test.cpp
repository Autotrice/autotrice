// T6-KW-COMBAT-TEXT: the second pass over the combat-text keywords, for the shapes the first pass
// (KW-COMBAT-TEXT) still refused: a parameterised combat keyword granted by Animate's `Keywords$`, the
// prevent-damage sentence forms carried by a Continuous grant, and the `Soulshift:N` shape. Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
QStringList continuousReasons(const QString &line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(line), reasons);
    return reasons;
}

QStringList animateReasons(const QString &line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(line), svars).unsupported;
}

QStringList animateManualReasons(const QString &line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(line), svars).manualReasons;
}
} // namespace

// Animate's `Keywords$` grants to a battlefield permanent, so a parameterised combat keyword a static grant
// carries is readable here too. Toxic is read; Bushido's trigger is not, so it reports the manual family.
TEST(T6KwCombatText, AnimateKeywordsCarryParameterisedCombatKeywords)
{
    const QStringList toxic =
        animateReasons(QStringLiteral("SP$ Animate | Defined$ Self | Keywords$ Toxic:9 | Duration$ Permanent"));
    EXPECT_TRUE(toxic.isEmpty()) << toxic.join(',').toStdString();
    const QStringList bushid =
        animateManualReasons(QStringLiteral("SP$ Animate | Defined$ Self | Keywords$ Bushido:1 | Duration$ Permanent"));
    EXPECT_TRUE(bushid.contains(QStringLiteral("granted-kw-manual:Bushido"))) << bushid.join(',').toStdString();
    EXPECT_TRUE(
        animateReasons(QStringLiteral("SP$ Animate | Defined$ Self | Keywords$ Bushido:1 | Duration$ Permanent"))
            .isEmpty());
}

// Bloodthirst puts its counters on as the creature enters, and the server reads that from printed keywords only, so a
// granted one would do nothing (#3649).
TEST(T6KwCombatText, AnimateKeywordsRefuseAGrantedBloodthirst)
{
    const QStringList reasons =
        animateReasons(QStringLiteral("SP$ Animate | Defined$ Self | Keywords$ Bloodthirst:3 | Duration$ Permanent"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("keyword:Bloodthirst:3"))) << reasons.join(',').toStdString();
}

// The same grant still refuses an amount nothing defines.
TEST(T6KwCombatText, AnimateKeywordsStillRefuseAnUnreadableAmount)
{
    const QStringList reasons =
        animateReasons(QStringLiteral("SP$ Animate | Defined$ Self | Keywords$ Bushido:X | Duration$ Permanent"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("keyword:Bushido:X"))) << reasons.join(',').toStdString();
}

// A Continuous grant carries the sentence keywords like a Pump does: effectPreventsDamage reads the granted
// line for the permanent that has it, so the shield is the same one a printed line gives.
TEST(T6KwCombatText, ContinuousGrantCarriesPreventDamageSentences)
{
    for (const char *sentence :
         {"Prevent all damage that would be dealt to CARDNAME.", "Prevent all damage that would be dealt by CARDNAME.",
          "Prevent all damage that would be dealt to and dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to CARDNAME.",
          "Prevent all combat damage that would be dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to and dealt by CARDNAME."}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") + QLatin1String(sentence);
        const QStringList reasons = continuousReasons(line);
        EXPECT_TRUE(reasons.isEmpty()) << sentence << ": " << reasons.join(',').toStdString();
    }
    // A near miss is not one of the forms.
    EXPECT_FALSE(continuousReasons(
                     QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Prevent all damage."))
                     .isEmpty());
}

// `Soulshift:N` is a shape: N is the amount `CalcKeywordN$` computes and no server reader acts on it. The
// computed N itself stays a separate reader, so the line can still be manual as a whole.
TEST(T6KwCombatText, ContinuousGrantReadsSoulshiftN)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Valid Spirit.YouCtrl")}};
    const QStringList reasons = continuousReasons(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Soulshift:N | CalcKeywordN$ X"), svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("keyword:Soulshift:N"))) << reasons.join(',').toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Continuous.CalcKeywordN"))) << reasons.join(',').toStdString();
}
