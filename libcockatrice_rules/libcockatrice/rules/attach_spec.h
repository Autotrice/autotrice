// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ATTACH_SPEC_H
#define COCKATRICE_RULES_ATTACH_SPEC_H

#include "card_script.h"
#include "cost.h"
#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What a card says about attaching (docs/forge-rules.md, "Attachment"). Parsing only: nothing here
 * attaches, pays or checks a target. It reads `K:Enchant:<valid>[:<description>]`,
 * `K:Equip:<cost>[:<valid>:<description>[:<extras>]]` and the `Attach` ability API (`A:AB$ / SP$ Attach`,
 * and `DB$ Attach` SVars through parseAbility).
 */
struct AttachSpec
{
    /// `K:Enchant:Creature.YouCtrl:creature you control`: what an Aura may be attached to.
    struct Enchant
    {
        QString valid;       ///< the selector as written (`Creature,Vehicle`)
        QString description; ///< `creature or Vehicle`, empty when absent
        /// Aura enchants a player (`Player`, `Opponent`); the selector is then not used.
        bool playerTarget = false;
        bool opponentOnly = false;                                              ///< `Opponent`
        ValidSelector::PlayerWord playerWord = ValidSelector::PlayerWord::None; ///< the player form, when playerTarget
        ValidSelector selector; ///< for permanents; unsupported parts make isSupported() false

        [[nodiscard]] bool isSupported() const
        {
            return playerTarget || selector.isSupported();
        }
        /// A permanent with @p facts as the host: No for a player-only Enchant, else its selector's answer.
        [[nodiscard]] rules::Match matchesCard(const CardFacts &facts) const;
        /// A player host: true when this Enchant line may enchant @p playerId, controlled by @p controllerId.
        [[nodiscard]] bool allowsPlayer(int playerId, int controllerId) const;
    };

    /// `K:Equip:2`, `K:Equip:Sac<1/Creature>`, `K:Equip:3:Creature.YouCtrl+Legendary:legendary creature`.
    struct Equip
    {
        QString costText; ///< the cost as written
        Cost cost;
        QString valid;       ///< restriction on the creature (`Creature.YouCtrl+Legendary`); empty = `Creature.YouCtrl`
        QString description; ///< `legendary creature`, empty when absent
        ValidSelector selector;     ///< of valid; unset (supported, no alternatives) when valid is empty
        QString extras;             ///< 4th field verbatim (`ActivationLimit$ 1`, `ReduceCost$ Y:...`)
        QStringList trailing;       ///< fields after the extras (reminder text, flavour name)
        int activationLimit = 0;    ///< from `ActivationLimit$ N` in extras, 0 = none
        bool fortify = false;       ///< a `K:Fortify` line: the same ability aimed at a land you control
        bool hasReduceCost = false; ///< extras carry `ReduceCost$` / `RaiseCost$`
        bool alternate = false;     ///< the second Equip synthesizeAlternateCosts makes from `AlternateCost$`

        [[nodiscard]] bool isSupported() const
        {
            return costPayable() && selector.isSupported() && !hasReduceCost;
        }
        /// An alternate cost may discard: offering it is the point of the second Equip.
        [[nodiscard]] bool costPayable() const
        {
            const QStringList reasons = cost.unsupportedReasons();
            return reasons.isEmpty() || (alternate && reasons == QStringList{QStringLiteral("cost:Discard")});
        }
    };

    /// One `Attach` ability (`AB$`/`SP$`/`DB$`).
    struct Ability
    {
        QString kind; ///< `AB`, `SP` or `DB`
        Cost cost;    ///< AB: its `Cost$`; SP: its `Cost$` or the face's mana cost (only when parsed with a face); DB:
                      ///< empty
        QString validTgts; ///< `ValidTgts$`, empty when it does not target
        ValidSelector tgts;
        int targetMin = -1;        ///< `TargetMin$`, -1 when absent
        int targetMax = -1;        ///< `TargetMax$`, -1 when absent
        QString object;            ///< `Object$`: what is attached; empty = the source card
        QString defined;           ///< `Defined$`: what it is attached to when not targeted
        QString choices;           ///< `Choices$`: the new host is chosen, not targeted
        QString playerChoices;     ///< `PlayerChoices$`: the host player is chosen, not named
        bool move = false;         ///< `Move$ True`: moves an already attached Aura
        bool optional = false;     ///< `Optional$ True`
        bool sorcerySpeed = false; ///< `SorcerySpeed$ True`
        int activationLimit = 0;   ///< `ActivationLimit$`
        bool isCurse = false;      ///< `IsCurse$ True`

        /// Attaches the source card to one target chosen by the controller, nothing else. `TargetMin$ 0` /
        /// `TargetMax$ 1` ("up to one target") is the same one-arrow form: the handler reads it.
        [[nodiscard]] bool isSimple() const
        {
            const bool oneTargetAtMost = (targetMin < 0 || targetMin == 0) && (targetMax < 0 || targetMax == 1);
            return !validTgts.isEmpty() && tgts.isSupported() && object.isEmpty() && choices.isEmpty() && !move &&
                   !optional && oneTargetAtMost;
        }
    };

    QList<Enchant> enchants;  ///< `K:Enchant` lines (an Aura normally has one)
    QList<Equip> equips;      ///< `K:Equip` lines
    QList<Ability> abilities; ///< `A:` Attach abilities

    [[nodiscard]] bool isEmpty() const
    {
        return enchants.isEmpty() && equips.isEmpty() && abilities.isEmpty();
    }
    /// True when every part parsed into something the server could act on.
    [[nodiscard]] bool isSupported() const;

    static AttachSpec parse(const CardFace &face);

    /// One `K:` line verbatim (`Enchant:Creature`). False when it is not an Enchant line.
    static bool parseEnchant(const QString &keyword, Enchant &out);
    /// One `K:` line verbatim (`Equip:2`). False when it is not an Equip line (`Equipped`, `Equip` alone).
    static bool parseEquip(const QString &keyword, Equip &out);
    /// KW-CREW: a `K:Crew:N` line (CR 702.122), @p power its N. False when it is not a Crew line or N is not a plain
    /// number (`Crew:X` stays manual); a `:ActivationLimit$ N` extra is read into @p activationLimit.
    static bool parseCrew(const QString &keyword, int &power, int &activationLimit);
    /// KW-STATION: whether @p keyword is the bare `Station` keyword (CR 702.184).
    static bool isStation(const QString &keyword);
    /// KW-STATION: the keyword as the activated ability it is, `AB$ Station | Cost$ 0 | SorcerySpeed$ True`.
    static ScriptAbility stationAsAbility();
    /// KW-CREW: a Crew keyword as the activated ability it is, `AB$ Crew | Cost$ 0 | CrewPower$ N`: the controller
    /// taps untapped creatures of total power N or more and the Vehicle becomes an artifact creature until end of turn
    /// (the `Crew` effect, resolved by the Tap/Untap handler family).
    static ScriptAbility crewAsAbility(int power, int activationLimit);
    /// KW-SADDLE: a `K:Saddle:N` line (CR 702.171), @p power its N. False when it is not a Saddle line or N is not a
    /// plain number.
    static bool parseSaddle(const QString &keyword, int &power);
    /// KW-SADDLE: a Saddle keyword as the activated ability it is, `AB$ Saddle | Cost$ 0 | SorcerySpeed$ True |
    /// CrewPower$ N`: the controller taps other untapped creatures of total power N or more and the Mount becomes
    /// saddled until end of turn (the `Saddle` effect, resolved by the Tap/Untap handler family).
    static ScriptAbility saddleAsAbility(int power);
    /// KW-RECONFIGURE (CR 702.151): a `K:Reconfigure:<cost>` line, @p cost its plain mana-style cost. False when it is
    /// not a Reconfigure line or the cost is empty or carries `|`, `$` or further `:` fields (those stay manual).
    static bool parseReconfigure(const QString &keyword, QString &cost);
    /// KW-RECONFIGURE: writes each Reconfigure keyword of @p face as the lines it stands for: a sorcery-speed Attach to
    /// another creature you control (only while unattached), a sorcery-speed Unattach (only while attached) and, once
    /// per face, a static that removes the Creature type while attached. Called from the per-face synthesis step.
    static void synthesizeReconfigure(CardFace &face);
    /// `AlternateCost$` (Forge offers it as a second ability): every `AB$` line and Equip keyword carrying one gets a
    /// copy that costs the alternate cost, appended after the existing ones. Called once per face, like
    /// synthesizeReconfigure; a cost the server can't pay then keeps the card manual with that cost's own reason.
    static void synthesizeAlternateCosts(CardFace &face);
    /// An ability whose API is `Attach`; face may be null for a `DB$` SVar. False for other APIs.
    static bool parseAbility(const CardFace *face, const ScriptAbility &line, Ability &out);

    /// ATT-S3: an Equip keyword read as the activated ability it is, `AB$ Attach | Cost$ <cost> |
    /// ValidTgts$ <valid or Creature.YouCtrl> | SorcerySpeed$ True`, so the ordinary ability machinery can run it.
    /// The `AB$ Attach` line an Equip stands for; equipAsAbility parses it. A keyword granted by a buff has no face
    /// to hold it, so the server stores this text in a synthesized one.
    static QString equipAbilityLine(const Equip &equip);
    static ScriptAbility equipAsAbility(const Equip &equip);

    /// The activated ability numbered @p index on @p face. Numbers below face.abilities.size() are the `A:`
    /// lines; the Equip keywords follow them in keyword order (the face's equips), so Command_ActivateAbility
    /// and the ability list share one numbering. @p equip is set for those; false when the index names nothing.
    static bool activatedAbility(const CardFace &face, int index, ScriptAbility &out, Equip *equip = nullptr);
    /// How many activated-ability numbers the face has: its `A:` lines plus its Equip keywords.
    static int activatedAbilityCount(const CardFace &face);
};

/// ATTACH-CHOICES: one alternative of `Choices$ Creature.sharesCardTypeWith AttachedBy Targeted.Creature,
/// Land.sharesCardTypeWith AttachedBy Targeted.Land` (Enchantment Alteration): a permanent matching `selector`, but
/// only while the card the moved Aura is attached to has card type `hostType`.
struct SharesTypeWithHostChoice
{
    QString selector;
    QString hostType;
};

/// Reads every comma alternative of @p choices as `<selector>.sharesCardTypeWith AttachedBy Targeted.<Type>`. Empty
/// when @p choices is not wholly of that form (the plain selector reader then judges it).
QList<SharesTypeWithHostChoice> parseSharesTypeWithHostChoices(const QString &choices);

} // namespace rules

#endif
