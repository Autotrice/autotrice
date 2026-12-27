// t8-968: Mode$ Championed (Mistbind Clique) is a registered trigger mode. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>

using namespace rules;

namespace
{
const char *kClique = "Name:Test Clique\nManaCost:3 U\nTypes:Creature Faerie Wizard\nPT:4/4\n"
                      "K:Champion:Faerie\n"
                      "T:Mode$ Championed | ValidCard$ Faerie | ValidSource$ Card.Self | TriggerZones$ Battlefield | "
                      "Execute$ TrigTapAll | TriggerDescription$ Tap lands.\n"
                      "SVar:TrigTapAll:DB$ TapAll | ValidTgts$ Player | ValidCards$ Land\n";

QStringList reasonsOf(const QString &text)
{
    QStringList out;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(T8968Championed, CliqueIsNoLongerRefusedForTheMode)
{
    const QStringList reasons = reasonsOf(QString::fromLatin1(kClique));
    EXPECT_FALSE(reasons.contains(QStringLiteral("trigger:Championed"))) << reasons.join(", ").toStdString();
}

TEST(T8968Championed, ModeParsesToTheChampionedEvent)
{
    const CardScript script = CardScript::parse(QString::fromLatin1(kClique));
    bool found = false;
    for (const ScriptAbility &trigger : script.faces[0].triggers) {
        if (trigger.api != QLatin1String("Championed")) {
            continue;
        }
        found = true;
        const TriggerSpec spec = TriggerSpec::parse(trigger);
        EXPECT_EQ(spec.event, TriggerSpec::Event::Championed);
        EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    }
    EXPECT_TRUE(found);
}

TEST(T8968Championed, AnUnknownParameterStaysRefused)
{
    QString text = QString::fromLatin1(kClique);
    text.replace(QStringLiteral("Execute$ TrigTapAll"), QStringLiteral("Bogus$ 1 | Execute$ TrigTapAll"));
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:Championed.Bogus"))) << reasons.join(", ").toStdString();
}
