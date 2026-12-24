// T8-410: Zone-move replacements with small bodies. A Moved line whose ReplaceWith$ body is a plain
// `DB$ ChangeZone | Defined$ ReplacedCard` (or a Cascade / Counter form) that only re-buckets the moved card is
// the card's own zone-move replacement. The scripts here are made-up cards shaped like the real ones.

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
struct Parsed
{
    ReplacementSpec spec;
    QStringList keys;
};

Parsed parseLine(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nTypes:Creature\n") + line + QLatin1Char('\n') + extra;
    const CardFace face = CardScript::parse(text).faces[0];
    QStringList keys;
    for (const auto &[k, v] : face.replacements[0].params) {
        keys.append(k);
    }
    return {ReplacementSpec::parse(face, face.replacements[0]), keys};
}
} // namespace

// Diagnostic pass: prints what the parser says about the slice's shapes. Replaced by real expectations below.
TEST(T8410ZoneMoveReplacements, Diagnostic)
{
    struct Case
    {
        const char *name;
        const char *line;
        const char *extra;
    };
    const Case cases[] = {
        {"etching",
         "R:Event$ Moved | ValidLKI$ Creature.DamagedByCard.YouCtrl;Emblem.YouCtrl | Destination$ Graveyard | "
         "ReplaceWith$ DBExile | ActiveZones$ Battlefield | Description$ x",
         "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile"},
        {"bosium",
         "R:Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ Graveyard | "
         "ReplaceWith$ MoveExile",
         "SVar:MoveExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile"},
        {"dodecapod",
         "R:Event$ Moved | ActiveZones$ Hand | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | Discard$ "
         "True | EffectOnly$ True | ReplaceWith$ SurpriseETB",
         "SVar:SurpriseETB:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Hand | Destination$ Battlefield | "
         "WithCountersType$ P1P1 | WithCountersAmount$ 2"},
        {"gather",
         "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | ReplaceWith$ ETBYourCtrl | Layer$ "
         "Control",
         "SVar:ETBYourCtrl:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
         "GainControl$ True"},
        {"cosmic",
         "R:Event$ Moved | ValidCard$ Permanent.YouCtrl | Origin$ Battlefield | Destination$ Graveyard | ReplaceWith$ "
         "Exile",
         "SVar:Exile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile | SubAbility$ "
         "DBDelayTrigger\nSVar:DBDelayTrigger:DB$ DelayedTrigger | RememberObjects$ ReplacedCard | Mode$ Phase | "
         "Phase$ End of Turn | Execute$ TrigReturn | TriggerDescription$ x\nSVar:TrigReturn:DB$ ChangeZone | Defined$ "
         "DelayTriggerRemembered | Destination$ Battlefield"},
        {"phoenix",
         "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
         "Card.Self | ReplaceWith$ ToHand",
         "SVar:ToHand:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ ReplacedCard | SubAbility$ "
         "DBEffect\nSVar:DBEffect:DB$ Effect | Triggers$ ComeBack | RememberObjects$ ReplacedCard"},
        {"kylox",
         "R:Event$ Moved | ValidLKI$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | ReplaceWith$ "
         "MoveLibrary",
         "SVar:MoveLibrary:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
         "LibraryPosition$ -1 | SubAbility$ ExileSelf\nSVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ "
         "Command | Destination$ Exile"},
        {"riversong",
         "R:Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | ReplaceWith$ "
         "DBExile",
         "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | SubAbility$ "
         "DBExileSelf\nSVar:DBExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"},
        {"lilah",
         "R:Event$ Moved | ValidCard$ Card.IsRemembered+YouOwn | Origin$ Stack | Destination$ Graveyard | Fizzle$ "
         "False | ReplaceWith$ ReplaceExile",
         "SVar:ReplaceExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | "
         "RememberChanged$ True | SubAbility$ DBPlot"},
        {"kumano-saga",
         "R:Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.IsRemembered | ReplaceWith$ "
         "ETBAddExtraCounter | ReplacementResult$ Updated",
         "SVar:ETBAddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
         "CounterNum$ 1 | SubAbility$ TrigRemoveSelf\nSVar:TrigRemoveSelf:DB$ ChangeZone | Defined$ Self | Origin$ "
         "Command | Destination$ Exile"},
    };
    for (const Case &c : cases) {
        const Parsed p = parseLine(c.line, c.extra);
        const QString rs = p.spec.redirect.reasons.join(u'|') + u'/' + p.spec.moveBody.reasons.join(u'|');
        std::cout << "T8410 " << c.name << " kind=" << int(p.spec.kind) << " label=" << p.spec.label.toStdString()
                  << " reasons=" << rs.toStdString() << std::endl;
    }
}
