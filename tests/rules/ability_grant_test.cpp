// Made-up Forge-syntax cards (no card names are special-cased); the shapes are the ones Forge's S: lines use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

const char *kLordHead = "Name:Test Lord\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n";

CardFace lord(const char *body)
{
    return face((QByteArray(kLordHead) + body).constData());
}

AbilityGrant grantOf(const CardFace &f)
{
    return AbilityGrant::parse(f.statics.value(0), f);
}

CardFacts land()
{
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Land"};
    c.youControl = true;
    return c;
}
} // namespace

TEST(AbilityGrant, ManaAbilityOnControlledLands)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Mana | Description$ x\n"
                            "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
    EXPECT_EQ(g.abilities, QStringList({"Mana"}));
    EXPECT_EQ(g.affected.matches(land()), Match::Yes);
}

TEST(AbilityGrant, SeveralNamesSplitOnAmpersand)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ A & B\n"
                            "SVar:A:AB$ Mana | Cost$ T | Produced$ G\n"
                            "SVar:B:AB$ Mana | Cost$ T | Produced$ R\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_EQ(g.abilities, QStringList({"A", "B"}));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
}

TEST(AbilityGrant, MissingSvarKeepsLegacyReason)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Nowhere\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_FALSE(g.supported());
    EXPECT_EQ(g.unsupported, QStringList({"static-param:Continuous.AddAbility"}));
}

TEST(AbilityGrant, UnreadableAbilityNamesItsApi)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Weird\n"
                            "SVar:Weird:AB$ NoSuchApi | Cost$ T\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_FALSE(g.supported());
    // AG1: the legacy reason stays first; the inner reasons follow with the `granted:` prefix.
    ASSERT_GE(g.unsupported.size(), 2);
    EXPECT_EQ(g.unsupported.first(), "static-param:Continuous.AddAbility.NoSuchApi");
    for (qsizetype i = 1; i < g.unsupported.size(); ++i) {
        EXPECT_TRUE(g.unsupported[i].startsWith("granted:")) << g.unsupported[i].toStdString();
    }
}

TEST(AbilityGrant, TriggerGrant)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Trig | AddSVar$ Draw\n"
                            "SVar:Trig:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                            "ValidCard$ Card.Self | Execute$ Draw | TriggerDescription$ When this dies, draw.\n"
                            "SVar:Draw:DB$ Draw | Defined$ You | NumCards$ 1\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_EQ(g.triggers, QStringList({"Trig"}));
    EXPECT_EQ(g.addSvars, QStringList({"Draw"}));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
}

TEST(AbilityGrant, AddSvarNeedsTheGrantorsSvar)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Trig | AddSVar$ Gone\n"
                            "SVar:Trig:Mode$ Taps | ValidCard$ Card.Self | Execute$ D\n"
                            "SVar:D:DB$ Draw | Defined$ You | NumCards$ 1\n");
    const AbilityGrant g = grantOf(f);
    // AG1: a name the grantor lacks is an inert AI hint, not a refusal.
    EXPECT_FALSE(g.unsupported.contains("svar-missing:Gone"));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(f, f.statics.value(0)).isEmpty());
}

TEST(AbilityGrant, StaticGrantIsOnePassOnly)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Inner\n"
                            "SVar:Inner:Mode$ Continuous | Affected$ Card.Self | AddAbility$ Mana\n"
                            "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_EQ(g.statics, QStringList({"Inner"}));
    EXPECT_TRUE(g.unsupported.contains("grant:nested"));
}

TEST(AbilityGrant, PlainStaticGrant)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Inner\n"
                            "SVar:Inner:Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | AddToughness$ 1\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
}

TEST(AbilityGrant, UnknownParamAndZoneAndKeywordOnlyLines)
{
    EXPECT_TRUE(grantOf(lord("S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying\n")).present == false);
    EXPECT_TRUE(grantOf(lord("S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Graveyard | AddAbility$ X\n"
                             "SVar:X:AB$ Mana | Cost$ T | Produced$ G\n"))
                    .present == false);
    const AbilityGrant odd = grantOf(lord("S:Mode$ Continuous | Affected$ Land | AddAbility$ X | Bogus$ 1\n"
                                          "SVar:X:AB$ Mana | Cost$ T | Produced$ G\n"));
    EXPECT_TRUE(odd.unsupported.contains("param:Continuous.Bogus"));
}

TEST(AbilityGrant, SelfAndEnchantedSelectors)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.EnchantedBy | AddAbility$ X\n"
                            "SVar:X:AB$ Mana | Cost$ T | Produced$ G\n");
    EXPECT_TRUE(grantOf(f).supported());
    const CardFace g = lord("S:Mode$ Continuous | AffectedDefined$ Self | AddAbility$ X\n"
                            "SVar:X:AB$ Mana | Cost$ T | Produced$ G\n");
    EXPECT_TRUE(grantOf(g).supported());
}

TEST(AbilityGrant, ManaGrantsRunAndNothingElseDoes)
{
    static_assert(!kAbilityGrantsRun && kManaGrantsRun, "S2 runs only granted mana abilities");
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Mana\n"
                            "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G\n");
    ASSERT_TRUE(grantOf(f).supported());
    EXPECT_TRUE(grantOf(f).manaOnly);
    EXPECT_TRUE(checkStaticLine(f, f.statics.value(0)).isEmpty());
    // A granted mana ability with a rider the server cannot run for a grantee stays manual.
    const CardFace rider = lord("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Mana\n"
                                "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ D\n"
                                "SVar:D:DB$ Effect | StaticAbilities$ St\n"
                                "SVar:St:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying\n");
    EXPECT_FALSE(grantOf(rider).manaOnly);
    // T5b-CONT-ADDABILITY: the mana path's own reason is named beside the granted API.
    EXPECT_EQ(checkStaticLine(rider, rider.statics.value(0)),
              QStringList({"static-param:Continuous.AddAbility.Mana", "granted:grant:Mana.rider"}));
    const CardFace draw = lord("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Dr\n"
                               "SVar:Dr:AB$ Draw | Cost$ T | NumCards$ 1\n");
    EXPECT_FALSE(grantOf(draw).manaOnly);
    // CONT-ADDABILITY: a granted activated ability that is not mana runs through the activate path now.
    EXPECT_TRUE(grantOf(draw).activatedOnly);
    EXPECT_TRUE(checkStaticLine(draw, draw.statics.value(0)).isEmpty());
    EXPECT_EQ(parseGrantedMana(f, ScriptAbility::parse(f.svars.value("Mana")), "G:7:Mana").source, "G:7:Mana");
    const CardFace t = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Trig\n"
                            "SVar:Trig:Mode$ Taps | ValidCard$ Card.Self | Execute$ D\n"
                            "SVar:D:DB$ Draw | Defined$ You | NumCards$ 1\n");
    EXPECT_TRUE(grantOf(t).triggerOnly); // CONT-ADDTRIGGER: a trigger-only grant now runs
    EXPECT_TRUE(checkStaticLine(t, t.statics.value(0)).isEmpty());
    const CardFace s = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Inner\n"
                            "SVar:Inner:Mode$ Continuous | Affected$ Card.Self | AddPower$ 1\n");
    // GRANT-STATIC: a keyword or P/T static granted to other permanents runs (the server reads it as theirs).
    EXPECT_TRUE(grantOf(s).otherStatics);
    EXPECT_TRUE(checkStaticLine(s, s.statics.value(0)).isEmpty());
}

TEST(AbilityGrant, SacrificeAndDiscardCostsRunOnTheActivatePath)
{
    // CONT-GRANTS-2: one Sac/Discard/Return part the ability-cost picker reads, the rest a cost v1 pays.
    const CardFace sac = lord("S:Mode$ Continuous | Affected$ Sliver | AddAbility$ L\n"
                              "SVar:L:AB$ GainLife | Cost$ Sac<1/CARDNAME> | LifeAmount$ 3 | Defined$ You\n");
    EXPECT_TRUE(grantOf(sac).activatedOnly);
    EXPECT_TRUE(checkStaticLine(sac, sac.statics.value(0)).isEmpty());
    const CardFace discard = lord("S:Mode$ Continuous | Affected$ Sliver | AddAbility$ R\n"
                                  "SVar:R:AB$ Draw | Cost$ T Discard<1/Card> | NumCards$ 1\n");
    EXPECT_TRUE(grantOf(discard).activatedOnly);
    EXPECT_TRUE(grantedCostPayable("2 Sac<1/Creature>"));
    EXPECT_TRUE(grantedCostPayable("T"));
    // R6a: the grantor as the sacrifice is read (OriginalHost); two picks and putting counters are not.
    EXPECT_TRUE(grantedCostPayable("T Sac<1/OriginalHost/Blazing Torch>"));
    EXPECT_FALSE(grantedCostPayable("Sac<1/CARDNAME> Discard<1/Card>"));
    EXPECT_TRUE(grantedCostPayable("3 Q"));
    EXPECT_TRUE(grantedCostPayable("SubCounter<2/SPORE>"));
    EXPECT_FALSE(grantedCostPayable("SubCounter<1/CHARGE> SubCounter<1/SPORE>"));
    EXPECT_FALSE(grantedCostPayable("1 AddCounter<1/M1M1>"));
    const CardFace torch = lord("S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddAbility$ D\n"
                                "SVar:D:AB$ Draw | Cost$ T Sac<1/OriginalHost/Torch> | NumCards$ 1\n");
    EXPECT_TRUE(grantOf(torch).activatedOnly);
    EXPECT_TRUE(checkStaticLine(torch, torch.statics.value(0)).isEmpty());
}

TEST(AbilityGrant, HintSvarsAloneChangeNothing)
{
    const CardFace hint = lord("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddSVar$ AE\n"
                               "SVar:AE:SVar:HasAttackEffect:TRUE\n");
    EXPECT_TRUE(grantOf(hint).hintOnly);
    EXPECT_FALSE(grantOf(hint).runs);
    EXPECT_TRUE(checkStaticLine(hint, hint.statics.value(0)).isEmpty());
    // AG1: a name that is no SVar on the face, or an SVar that is no ability line, is an inert hint too.
    const CardFace missing = lord("S:Mode$ Continuous | Affected$ Creature | AddSVar$ Nope\n");
    EXPECT_TRUE(grantOf(missing).hintOnly);
    EXPECT_TRUE(checkStaticLine(missing, missing.statics.value(0)).isEmpty());
    const CardFace count = lord("S:Mode$ Continuous | Affected$ Creature | AddSVar$ X\n"
                                "SVar:X:Count$CardPower\n");
    EXPECT_TRUE(grantOf(count).hintOnly);
    EXPECT_TRUE(checkStaticLine(count, count.statics.value(0)).isEmpty());
}

// AG1: AddSVar$ never adds a reason of its own beside other keys; the line's reasons come from those keys.
TEST(AbilityGrant, AddSvarBesideOtherKeysNeverRefusesAlone)
{
    const CardFace pt = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddSVar$ Nope\n");
    EXPECT_TRUE(checkStaticLine(pt, pt.statics.value(0)).isEmpty());
    const CardFace kw = lord(
        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | AddSVar$ Nope,X\nSVar:X:Count$Foo\n");
    EXPECT_TRUE(checkStaticLine(kw, kw.statics.value(0)).isEmpty());
    // A refused grant beside it keeps its own reason and none for AddSVar$.
    const CardFace bad = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ T | AddSVar$ Nope\n"
                              "SVar:T:Mode$ Bogus | Execute$ D\nSVar:D:DB$ Draw | Defined$ You\n");
    const QStringList reasons = checkStaticLine(bad, bad.statics.value(0));
    EXPECT_TRUE(reasons.contains("static-param:Continuous.AddTrigger")) << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains("static-param:Continuous.AddSVar")) << reasons.join(",").toStdString();
}

// AG1: `Secondary$ True` on the outer Continuous line is a text marker in every reader of the line.
TEST(AbilityGrant, SecondaryMarkerOnTheOuterLineIsIgnored)
{
    const CardFace pt = lord("S:Mode$ Continuous | Secondary$ True | Affected$ Creature.YouCtrl | AddPower$ 1\n");
    EXPECT_TRUE(checkStaticLine(pt, pt.statics.value(0)).isEmpty());
    EXPECT_EQ(PtStatic::parse(pt.statics.value(0)).kind, PtStatic::Additive);
    const CardFace set = lord("S:Mode$ Continuous | Secondary$ True | Affected$ Creature.YouCtrl | SetPower$ 3\n");
    EXPECT_EQ(PtStatic::parse(set.statics.value(0)).kind, PtStatic::Set);
    const CardFace kw =
        lord("S:Mode$ Continuous | Secondary$ True | Affected$ Creature.YouCtrl | AddKeyword$ Flying\n");
    EXPECT_TRUE(KeywordGrant::parse(kw.statics.value(0), kw.svars).supported());
    EXPECT_TRUE(checkStaticLine(kw, kw.statics.value(0)).isEmpty());
    const CardFace trig = lord("S:Mode$ Continuous | Secondary$ True | Affected$ Creature.YouCtrl | AddTrigger$ T\n"
                               "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ D\n"
                               "SVar:D:DB$ Draw | Defined$ You | NumCards$ 1\n");
    EXPECT_TRUE(grantOf(trig).supported()) << grantOf(trig).unsupported.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(trig, trig.statics.value(0)).isEmpty());
    // Another value is not the marker.
    const CardFace odd = lord("S:Mode$ Continuous | Secondary$ False | Affected$ Creature.YouCtrl | AddPower$ 1\n");
    EXPECT_FALSE(checkStaticLine(odd, odd.statics.value(0)).isEmpty());
}

// AG1: a refused granted line keeps the legacy reason and adds its own reasons with the `granted:` prefix.
TEST(AbilityGrant, RefusedGrantedLinesAddInnerReasons)
{
    const CardFace trig = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ T\n"
                               "SVar:T:Mode$ Bogus | Execute$ D\n"
                               "SVar:D:DB$ Draw | Defined$ You\n");
    const AbilityGrant g = grantOf(trig);
    EXPECT_FALSE(g.supported());
    EXPECT_TRUE(g.unsupported.contains("static-param:Continuous.AddTrigger"));
    const QStringList reasons = checkStaticLine(trig, trig.statics.value(0));
    EXPECT_TRUE(reasons.contains("static-param:Continuous.AddTrigger")) << reasons.join(",").toStdString();
    bool inner = false;
    for (const QString &why : reasons) {
        inner = inner || why.startsWith("granted:");
    }
    EXPECT_TRUE(inner) << reasons.join(",").toStdString();
    // An unreadable name has no inner reason to add.
    const CardFace gone = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Gone\n");
    const QStringList goneReasons = checkStaticLine(gone, gone.statics.value(0));
    EXPECT_TRUE(goneReasons.contains("static-param:Continuous.AddTrigger"));
    for (const QString &why : goneReasons) {
        EXPECT_FALSE(why.startsWith("granted:"));
    }
}

TEST(AbilityGrant, AddSvarBesideTheGrantedLinesAndMixedGrantsRun)
{
    const CardFace cover =
        lord("S:Mode$ Continuous | Affected$ Creature.EnchantedBy | AddAbility$ ABDraw | AddSVar$ D\n"
             "SVar:ABDraw:AB$ Draw | Cost$ T | NumCards$ 1 | SubAbility$ D\n"
             "SVar:D:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n");
    EXPECT_TRUE(grantOf(cover).activatedOnly);
    EXPECT_TRUE(checkStaticLine(cover, cover.statics.value(0)).isEmpty());
    const CardFace mixed = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Mana & Dr\n"
                                "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G\n"
                                "SVar:Dr:AB$ Draw | Cost$ 1 | NumCards$ 1\n");
    const AbilityGrant g = grantOf(mixed);
    EXPECT_FALSE(g.manaOnly);
    EXPECT_FALSE(g.activatedOnly);
    EXPECT_TRUE(g.runs);
    EXPECT_EQ(g.manaAbilities, QStringList({"Mana"}));
    EXPECT_EQ(g.activatedAbilities, QStringList({"Dr"}));
    EXPECT_TRUE(checkStaticLine(mixed, mixed.statics.value(0)).isEmpty());
}

TEST(AbilityGrant, AddSVarNamesMaySplitOnCommas)
{
    const CardFace f = lord("S:Mode$ Continuous | AffectedDefined$ Enchanted | AddTrigger$ T | AddSVar$ A,B\n"
                            "SVar:T:Mode$ Untaps | ValidCard$ Card.Self | Execute$ A | TriggerZones$ Battlefield\n"
                            "SVar:A:DB$ GainLife | LifeAmount$ 1 | SubAbility$ B\n"
                            "SVar:B:DB$ Draw\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_EQ(g.addSvars, QStringList({"A", "B"}));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
    EXPECT_TRUE(g.triggerOnly);
}

// GRANT-COST: an AddStaticAbility$ line that is a cost mode runs as the receiver's own cost static, apart from the
// keyword / P/T statics (otherStatics); a mix of the two, a Station line or another zone does not run.
TEST(AbilityGrant, CostStaticsAreGrantedAsTheReceiversOwn)
{
    const CardFace cost = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Cheap\n"
                               "SVar:Cheap:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | "
                               "Amount$ 1\n");
    const AbilityGrant g = grantOf(cost);
    EXPECT_TRUE(g.costStatics);
    EXPECT_FALSE(g.otherStatics);
    EXPECT_TRUE(g.runs) << g.unsupported.join(",").toStdString();

    const CardFace raise = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Tax\n"
                                "SVar:Tax:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1\n");
    EXPECT_TRUE(grantOf(raise).costStatics);

    const CardFace mixed = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Cheap & Fly\n"
                                "SVar:Cheap:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Amount$ 1\n"
                                "SVar:Fly:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying\n");
    EXPECT_FALSE(grantOf(mixed).costStatics);
    EXPECT_FALSE(grantOf(mixed).runs);

    const CardFace keyword = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Fly\n"
                                  "SVar:Fly:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying\n");
    EXPECT_FALSE(grantOf(keyword).costStatics);
    EXPECT_TRUE(grantOf(keyword).otherStatics);

    const CardFace elsewhere = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | EffectZone$ Graveyard | "
                                    "AddStaticAbility$ Cheap\n"
                                    "SVar:Cheap:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Amount$ 1\n");
    EXPECT_FALSE(grantOf(elsewhere).costStatics);
}

// J2c: a granted Phase trigger and a granted trigger whose body is a counter chain are judged like printed ones.
TEST(AbilityGrant, GrantedPhaseTriggerIsRead)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Up\n"
                            "SVar:Up:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                            "Execute$ Gain | TriggerDescription$ At the beginning of your upkeep, gain 1.\n"
                            "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n");
    const AbilityGrant g = grantOf(f);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
    EXPECT_TRUE(g.triggerOnly);
    EXPECT_TRUE(checkStaticLine(f, f.statics.value(0)).isEmpty());
}

TEST(AbilityGrant, GrantedCounterChainTriggerIsRead)
{
    const CardFace put = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ T\n"
                              "SVar:T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | Execute$ P\n"
                              "SVar:P:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n");
    EXPECT_TRUE(grantOf(put).supported()) << grantOf(put).unsupported.join(",").toStdString();
    const CardFace mult = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ T\n"
                               "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ M\n"
                               "SVar:M:DB$ MultiplyCounter | Defined$ Self | CounterType$ P1P1\n");
    EXPECT_TRUE(grantOf(mult).supported()) << grantOf(mult).unsupported.join(",").toStdString();
    const CardFace rem = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ T\n"
                              "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ R\n"
                              "SVar:R:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n");
    EXPECT_TRUE(grantOf(rem).supported()) << grantOf(rem).unsupported.join(",").toStdString();
    const CardFace move =
        lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ T\n"
             "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ M\n"
             "SVar:M:DB$ MoveCounter | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | CounterNum$ 1\n");
    EXPECT_TRUE(grantOf(move).supported()) << grantOf(move).unsupported.join(",").toStdString();
}

// J2c: `Secondary$ True` on a granted inner static only marks a repeated text line, so the grant still runs (the
// max-speed self grants: a static with a Condition that grants the real static to itself).
TEST(AbilityGrant, SecondaryMarkerOnAGrantedStaticIsIgnored)
{
    const CardFace pt = lord("S:Mode$ Continuous | AffectedDefined$ Self | Condition$ MaxSpeed | AddStaticAbility$ In\n"
                             "SVar:In:Mode$ Continuous | Secondary$ True | AffectedDefined$ Self | AddPower$ 1 | "
                             "AddToughness$ 2\n");
    const AbilityGrant g = grantOf(pt);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
    EXPECT_TRUE(g.otherStatics);
    EXPECT_TRUE(g.runs);
    EXPECT_TRUE(checkStaticLine(pt, pt.statics.value(0)).isEmpty());

    const CardFace kw =
        lord("S:Mode$ Continuous | AffectedDefined$ Self | Condition$ MaxSpeed | AddStaticAbility$ A & B\n"
             "SVar:A:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Deathtouch | Secondary$ True\n"
             "SVar:B:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddKeyword$ First Strike | "
             "Secondary$ True\n");
    EXPECT_TRUE(grantOf(kw).runs) << grantOf(kw).unsupported.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(kw, kw.statics.value(0)).isEmpty());
    // The marker is not stripped from a line that is genuinely unreadable.
    const CardFace odd = lord("S:Mode$ Continuous | AffectedDefined$ Self | AddStaticAbility$ In\n"
                              "SVar:In:Mode$ Continuous | Secondary$ True | AffectedDefined$ Self | Bogus$ 1\n");
    EXPECT_FALSE(grantOf(odd).runs);
}

// R6a: OriginalHost on a granted ability names the grantor, so the chain is read.
TEST(AbilityGrant, OriginalHostIsReadForGrantedAbilities)
{
    const CardFace defined =
        lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ P\n"
             "SVar:P:AB$ PutCounter | Cost$ T | Defined$ OriginalHost | CounterType$ P1P1 | CounterNum$ 1\n");
    EXPECT_TRUE(grantOf(defined).activatedOnly) << grantOf(defined).unsupported.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(defined, defined.statics.value(0)).isEmpty());
}

// R6a: the grant categories with their own server reader, and a static no reader runs stays manual.
TEST(AbilityGrant, PlayPanharmoniconAndReplacementGrants)
{
    const CardFace play = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ P\n"
                               "SVar:P:Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | "
                               "MayPlay$ True\n");
    EXPECT_TRUE(grantOf(play).playStatics);
    EXPECT_TRUE(grantOf(play).runs) << grantOf(play).unsupported.join(",").toStdString();
    EXPECT_TRUE(checkStaticLine(play, play.statics.value(0)).isEmpty());

    const CardFace pan =
        lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ H\n"
             "SVar:H:Mode$ Panharmonicon | ValidMode$ Attacks | ValidCard$ Permanent.YouCtrl | ValidCause$ Creature\n");
    EXPECT_TRUE(grantOf(pan).panharmoniconStatics);
    EXPECT_TRUE(checkStaticLine(pan, pan.statics.value(0)).isEmpty());

    const CardFace repl = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddReplacementEffect$ W\n"
                               "SVar:W:Event$ DamageDone | ValidTarget$ You | Prevent$ True\n");
    EXPECT_TRUE(grantOf(repl).replacementStatics);
    EXPECT_TRUE(checkStaticLine(repl, repl.statics.value(0)).isEmpty());

    const CardFace other = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ T\n"
                                "SVar:T:Mode$ Continuous | Affected$ Card.Self | AddType$ Artifact\n");
    EXPECT_FALSE(grantOf(other).playStatics);
    EXPECT_FALSE(grantOf(other).panharmoniconStatics);
}

// CR 605.1a: a Mana line that targets, or a loyalty one, is granted as an activated ability, not a mana ability.
TEST(AbilityGrant, AGrantedManaLineThatIsNoManaAbilityIsAnActivatedAbility)
{
    const char *targeting = "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ A\n"
                            "SVar:A:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ B\n"
                            "SVar:B:DB$ GainLife | ValidTgts$ Player | LifeAmount$ 1\n";
    const char *loyalty = "S:Mode$ Continuous | Affected$ Planeswalker.YouCtrl | AddAbility$ A\n"
                          "SVar:A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R\n";
    for (const char *body : {targeting, loyalty}) {
        const CardFace f = lord(body);
        const AbilityGrant g = grantOf(f);
        EXPECT_TRUE(g.supported()) << g.unsupported.join(",").toStdString();
        EXPECT_TRUE(g.manaAbilities.isEmpty()) << body;
        EXPECT_EQ(g.activatedAbilities, QStringList({"A"})) << body;
    }
    const CardFace plain = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ A\n"
                                "SVar:A:AB$ Mana | Cost$ T | Produced$ G\n");
    EXPECT_EQ(grantOf(plain).manaAbilities, QStringList({"A"}));
    EXPECT_TRUE(grantOf(plain).activatedAbilities.isEmpty());
    EXPECT_FALSE(grantedActivationRuns(plain, grantedAbilityLine(plain, QStringLiteral("A")), true));
}

// The stack path has no ManaReflected resolver: such a line that is no mana ability is refused, not half-run.
TEST(AbilityGrant, AGrantedReflectedManaLineThatTargetsIsRefused)
{
    const CardFace f = lord("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ A\n"
                            "SVar:A:AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | "
                            "ReflectProperty$ Is | SubAbility$ B\n"
                            "SVar:B:DB$ GainLife | ValidTgts$ Player | LifeAmount$ 1\n");
    EXPECT_FALSE(grantOf(f).supported());
}

// An Effect's `Abilities$` carries a targeting Mana line as an activated ability of the effect object.
TEST(AbilityGrant, AnEffectCarriesAManaLineThatTargets)
{
    const CardFace f = face("Name:Test Idol\nManaCost:2\nTypes:Artifact\n"
                            "A:AB$ Effect | Cost$ T | Duration$ Permanent | Abilities$ A\n"
                            "SVar:A:AB$ Mana | Cost$ 1 | ActivationZone$ Command | Produced$ C | SubAbility$ B\n"
                            "SVar:B:DB$ GainLife | ValidTgts$ Player | LifeAmount$ 1\n");
    const FaceSupport support = checkSupport(f);
    for (const AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(",").toStdString();
    }
}

// CR 605.1a: a loyalty ability that adds mana is no mana ability, so `GainsValidAbilities$` sorts it as such.
TEST(AbilityGrant, GainedAbilityFilterDoesNotCountALoyaltyAbilityAsAManaAbility)
{
    const ScriptAbility line =
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Produced$ R"));
    GainedAbilities::AbilityFilter filter;
    filter.mana = true;
    EXPECT_FALSE(filter.accepts(line));
    filter.mana = false;
    EXPECT_TRUE(filter.accepts(line));
}
