/** @file choosesource_prevention_spec_test.cpp
 *  @brief CHOOSESOURCE-PREVENT: `PreventionEffect$ True | ReplaceWith$ <exile the Effect>` lines naming the chosen
 *         source are read into ReplacementSpec::prevention (chosenSource / nextOnly). A plain line (target You, no
 * narrowing) is supported: the server keeps it as a once-only shield tied to the ChooseSource pick. A narrowed source
 * or another target stays manual. Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parse(const QString &line, const QString &body)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert("Body", body);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const QString kBody = QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");

QString line(const QString &source, const QString &target = QStringLiteral("You"))
{
    return QStringLiteral("Event$ DamageDone | ValidSource$ ") + source + QStringLiteral(" | ValidTarget$ ") + target +
           QStringLiteral(" | ReplaceWith$ Body | PreventionEffect$ True | Description$ x");
}
} // namespace

TEST(ChoosesourcePreventionSpec, ChosenSourceNextOnly)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict,Emblem.ChosenCard"), kBody);
    EXPECT_TRUE(spec.prevention().present);
    EXPECT_TRUE(spec.prevention().chosenSource);
    EXPECT_TRUE(spec.prevention().nextOnly);
    EXPECT_TRUE(spec.prevention().targetYou);
    EXPECT_FALSE(spec.prevention().anySource);
    EXPECT_TRUE(spec.prevention().supported()); // the server keeps it as a once-only shield on the chosen source
}

TEST(ChoosesourcePreventionSpec, ColorNarrowing)
{
    // The narrowing is judged by the server when the shield is made (the choice is restricted, CR 609.7).
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict+RedSource"), kBody);
    EXPECT_TRUE(spec.prevention().chosenSource);
    EXPECT_TRUE(spec.prevention().source.isSupported());
    EXPECT_TRUE(spec.prevention().narrowsSource);
    EXPECT_TRUE(spec.prevention().supported());
}

TEST(ChoosesourcePreventionSpec, TypeAndColorWordsAndNonStrictChosenCard)
{
    for (const char *source :
         {"Card.ChosenCardStrict+Artifact", "Card.ChosenCardStrict+Land", "Card.ChosenCard+ChosenColorSource",
          "Card.ChosenCard+BlueSource", "Card.ChosenCardStrict+BlackSource,Card.ChosenCardStrict+RedSource",
          "Card.ChosenCardStrict+withShadow"}) {
        const ReplacementSpec spec = parse(line(QString::fromLatin1(source)), kBody);
        EXPECT_TRUE(spec.prevention().supported()) << source;
        EXPECT_TRUE(spec.prevention().narrowsSource) << source;
    }
}

TEST(ChoosesourcePreventionSpec, UnreadNarrowingStaysManual)
{
    // The facts carry no colours for a remembered (or exiled, discarded) set, so the shield could never judge the
    // source (#2288). They carry those of a sacrificed card only for an ability whose cost recorded it.
    for (const char *ref : {"Remembered", "Sacrificed", "Exiled", "Discarded", "TriggeredCards", "TriggeredAttacker"}) {
        const QString source = QStringLiteral("Card.ChosenCardStrict+SharesColorWith ") + QLatin1String(ref);
        EXPECT_FALSE(parse(line(source), kBody).prevention().supported()) << ref;
    }
    EXPECT_FALSE(parse(line("Emblem.ChosenCard+Red"), kBody).prevention().supported());
}

TEST(ChoosesourcePreventionSpec, PlainPreventAllThisTurn)
{
    // `Prevent$ True` with no body: every damage event from the chosen source, not just the next one.
    const QString plain = QStringLiteral(
        "Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ValidTarget$ You | Prevent$ True");
    const ReplacementSpec spec = parse(plain, QString());
    EXPECT_TRUE(spec.prevention().chosenSource);
    EXPECT_FALSE(spec.prevention().nextOnly);
    EXPECT_TRUE(spec.prevention().supported());
    // No ValidTarget$: the shield is keyed on the source alone and covers any victim (t8-407).
    const QString anyTarget =
        QStringLiteral("Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | Prevent$ True");
    EXPECT_TRUE(parse(anyTarget, QString()).prevention().supported());
}

TEST(ChoosesourcePreventionSpec, OtherTargetStaysManual)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict", "Player"), kBody);
    EXPECT_TRUE(spec.prevention().chosenSource);
    EXPECT_FALSE(spec.prevention().supported());
}

TEST(ChoosesourcePreventionSpec, OtherBodyIsNotRead)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict"), QStringLiteral("DB$ GainLife | LifeAmount$ 1"));
    EXPECT_FALSE(spec.prevention().chosenSource);
    EXPECT_FALSE(spec.prevention().nextOnly);
}

TEST(ChoosesourcePreventionSpec, OrdinarySourceIsNotChosen)
{
    const ReplacementSpec spec = parse(line("Creature.Red"), kBody);
    EXPECT_FALSE(spec.prevention().chosenSource);
    EXPECT_FALSE(spec.prevention().nextOnly);
}

namespace
{
QStringList chooseReasons(const QString &choices)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:W\nTypes:Enchantment\nA:AB$ ChooseSource | Cost$ 1 | Choices$ ") + choices +
        QStringLiteral(" | SubAbility$ DBEffect\nSVar:DBEffect:DB$ Effect | Name$ x\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(ChoosesourcePreventionSpec, ChoicesReadColourTypeAndChosenColorWords)
{
    for (const char *choices : {"Card,Emblem", "Card.RedSource", "Card.RedSource,Card.BlackSource", "Land", "Artifact",
                                "Card.Artifact", "Card.ChosenColorSource", "Card.YouCtrl,Emblem.YouCtrl"}) {
        EXPECT_FALSE(chooseReasons(QString::fromLatin1(choices)).contains(QStringLiteral("choosesource:choices")))
            << choices;
    }
    EXPECT_TRUE(chooseReasons(QStringLiteral("Card.SharesColorWith ActivationColor"))
                    .contains(QStringLiteral("choosesource:choices")));
    EXPECT_TRUE(chooseReasons(QStringLiteral("Player")).contains(QStringLiteral("choosesource:choices")));
}

// ---- RX1: once-only Effect prevention shields (the Effect path: EffectStaticSpec::parse) ----

#include <libcockatrice/rules/effects/effect_static.h>

namespace
{
const char *kTail = "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile";

EffectStaticSpec effectSpec(const QString &linkExtra, const QString &replLine, const QString &tail = kTail)
{
    const QMap<QString, QString> svars{{"RPrev", replLine}, {"ExileEffect", tail}};
    return EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | ReplacementEffects$ RPrev" + linkExtra), svars);
}

QString onceLine(const QString &source, const QString &target = QString())
{
    return "Event$ DamageDone | ValidSource$ " + source + (target.isEmpty() ? QString() : " | ValidTarget$ " + target) +
           " | ReplaceWith$ ExileEffect | PreventionEffect$ True | Description$ x";
}

const QString kChosen = QStringLiteral("Card.ChosenCardStrict,Emblem.ChosenCard");
} // namespace

TEST(EffectOnceShieldSpec, ChosenSourceNoVictimIsRead)
{
    // Penance / Pilgrim of Justice: no ValidTarget (any victim). One event can hit several victims at once and the
    // once-only shield covers all of them and is used up after the event (#3290).
    const EffectStaticSpec spec =
        effectSpec("", onceLine("Card.ChosenCardStrict+BlackSource,Card.ChosenCardStrict+RedSource"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    const EffectReplacementLine read =
        effectReplacementLine(onceLine("Card.ChosenCardStrict+RedSource"), {{"ExileEffect", kTail}});
    EXPECT_TRUE(read.retiresEffect);
    CardFace face;
    face.svars.insert("ExileEffect", kTail);
    const ReplacementSpec parsed = ReplacementSpec::parse(face, read.line);
    EXPECT_TRUE(parsed.prevention().chosenSource);
    EXPECT_TRUE(parsed.prevention().nextOnly) << "the rewritten line must still be a once-only shield";
    EXPECT_TRUE(parsed.prevention().supported());
}

TEST(EffectOnceShieldSpec, ChosenSourceImprintedCardVictim)
{
    // Charm Peddler: ValidTarget$ Card.IsImprinted with ImprintCards$ Targeted.
    const EffectStaticSpec spec =
        effectSpec(" | ValidTgts$ Creature | ImprintCards$ Targeted", onceLine(kChosen, "Card.IsImprinted"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    // Without an imprinted set the line reads nothing.
    EXPECT_FALSE(effectSpec("", onceLine(kChosen, "Card.IsImprinted")).supported());
    // A bare card victim is not a held set: stays manual.
    EXPECT_FALSE(effectSpec("", onceLine(kChosen, "Card")).supported());
    EXPECT_FALSE(effectSpec("", onceLine(kChosen, "Creature.Other")).supported());
}

TEST(EffectOnceShieldSpec, ChosenSourceYouWithUnreadRememberObjects)
{
    // Form 2: Righteous Aura / Seasoned Tactician carry a RememberObjects$ Remembered no line reads.
    const EffectStaticSpec spec = effectSpec(" | RememberObjects$ Remembered", onceLine(kChosen, "You"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    // Other shapes keep refusing RememberObjects.
    EXPECT_FALSE(
        effectSpec(" | RememberObjects$ Remembered | Duration$ Permanent", onceLine(kChosen, "You")).supported());
}

TEST(EffectOnceShieldSpec, TailWithAnotherKeyStaysRefused)
{
    const QString tail = "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile | Mandatory$ True";
    EXPECT_FALSE(effectSpec("", onceLine(kChosen, "You"), tail).supported());
    EXPECT_FALSE(effectSpec("", onceLine("Creature.Red", "You"), tail).supported());
}

TEST(EffectOnceShieldSpec, NonChosenOncePreventionReadsHeldSets)
{
    // Form 3: Mercenaries (IsRemembered), Dazzling Reflection (IsImprinted), no body beyond the tail.
    const EffectStaticSpec rem = effectSpec(" | RememberObjects$ Self", onceLine("Card.IsRemembered", "You"));
    EXPECT_TRUE(rem.supported()) << rem.reasons.join(",").toStdString();
    const EffectStaticSpec imp =
        effectSpec(" | ImprintCards$ Targeted | ValidTgts$ Creature", onceLine("Card.IsImprinted"));
    EXPECT_TRUE(imp.supported()) << imp.reasons.join(",").toStdString();
    const EffectReplacementLine read =
        effectReplacementLine(onceLine("Card.IsRemembered", "You"), {{"ExileEffect", kTail}});
    EXPECT_TRUE(read.retiresEffect);
    EXPECT_TRUE(read.sourceRemembered);
    CardFace face;
    face.svars.insert("ExileEffect", kTail);
    const ReplacementSpec parsed = ReplacementSpec::parse(face, read.line);
    EXPECT_TRUE(parsed.prevention().supported());
    EXPECT_FALSE(parsed.prevention().chosenSource);
    EXPECT_TRUE(parsed.prevention().retiresEffect);
    EXPECT_TRUE(parsed.prevention().targetYou);
}

TEST(EffectOnceShieldSpec, ChosenTypeSourceStaysRefused)
{
    // Circle of Solace: the type the host card chose is now kept when the Effect is made.
    const EffectStaticSpec spec = effectSpec("", onceLine("Card.ChosenType+inZoneBattlefield", "You"));
    EXPECT_TRUE(spec.supported());
}

TEST(EffectOnceShieldSpec, PlainOnceLineWithoutTailIsNotRetiring)
{
    // A `PreventionEffect$ True` line with some other body is RX2, not this slice.
    const EffectStaticSpec spec = effectSpec("", onceLine("Card.IsRemembered", "You"), "DB$ GainLife | LifeAmount$ 1");
    EXPECT_FALSE(spec.supported());
}

TEST(ChoosesourcePreventionSpec, SelfExileOnlyChainIsRefusedAndSingleStepBodyIsAccepted)
{
    auto parseWithFace = [](const QString &repLine, const QString &body) {
        CardFace face;
        face.replacements.append(ScriptAbility::parse(repLine));
        face.svars.insert("Body", body);
        return std::pair{face, ReplacementSpec::parse(face, face.replacements[0])};
    };

    // A DamageDone replacement whose only link is a self-exile tail must be refused.
    const auto [exileFace, exileOnly] = parseWithFace(
        QStringLiteral("Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Body | Description$ x"), kBody);
    EXPECT_FALSE(exileOnly.bodySupported(exileFace));

    // A single real replacement step (Purity's own line and gain-life body) must remain accepted.
    CardFace purityFace;
    purityFace.replacements.append(ScriptAbility::parse(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Body | "
                       "PreventionEffect$ True | IsCombat$ False | Description$ x")));
    purityFace.svars.insert(QStringLiteral("Body"),
                            QStringLiteral("DB$ GainLife | Defined$ ReplacedTarget | LifeAmount$ X"));
    purityFace.svars.insert(QStringLiteral("X"), QStringLiteral("ReplaceCount$DamageAmount"));
    const ReplacementSpec purity = ReplacementSpec::parse(purityFace, purityFace.replacements[0]);
    EXPECT_TRUE(purity.bodySupported(purityFace));

    // `Prevent$ True` with a body prevents the damage and runs the body in its place (Sokrates, #4249).
    const auto [mixedFace, mixed] = parseWithFace(
        QStringLiteral("Event$ DamageDone | ValidTarget$ You | Prevent$ True | ReplaceWith$ Body | Description$ x"),
        QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1"));
    EXPECT_TRUE(mixed.bodySupported(mixedFace));
    EXPECT_EQ(mixed.damageBody().api, ReplacementSpec::DamageBody::Chain);
    EXPECT_TRUE(mixed.damageBody().prevention);
}
