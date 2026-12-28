// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "set_state_spec.h"

#include "defined_spec.h"
#include "script_support.h"
#include "static_condition.h"
#include "target_spec.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{
bool isTrue(const QString &v)
{
    return v.trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
}

bool validCompare(const QString &c)
{
    static const QRegularExpression re(QStringLiteral("^(GE|GT|LE|LT|EQ|NE)\\d+$"));
    return c.isEmpty() || re.match(c.trimmed()).hasMatch();
}
} // namespace

QStringList SetStateSpec::Condition::unsupportedReasons() const
{
    QStringList r;
    if (!checkSVar.isEmpty() || !svarCompare.isEmpty()) {
        r.append(QStringLiteral("condition:CheckSVar"));
    }
    if (!defined.isEmpty()) {
        r.append(QStringLiteral("condition:Defined.") + defined);
    }
    if (!zone.isEmpty() && zone != QLatin1String("Battlefield")) {
        r.append(QStringLiteral("condition:Zone.") + zone);
    }
    if (!present.isEmpty()) {
        for (const QString &part : presentSelector.unsupported) {
            r.append(QStringLiteral("valid:") + part);
        }
    }
    if (!validCompare(compare)) {
        r.append(QStringLiteral("condition:Compare.") + compare);
    }
    if (present.isEmpty() && !compare.isEmpty()) {
        r.append(QStringLiteral("condition:Compare.withoutPresent"));
    }
    return r;
}

QString SetStateSpec::modeName(Mode mode)
{
    switch (mode) {
        case Transform:
            return QStringLiteral("Transform");
        case Flip:
            return QStringLiteral("Flip");
        case TurnFaceUp:
            return QStringLiteral("TurnFaceUp");
        case TurnFaceDown:
            return QStringLiteral("TurnFaceDown");
        case Specialize:
            return QStringLiteral("Specialize");
        case Unspecialize:
            return QStringLiteral("Unspecialize");
        case Meld:
            return QStringLiteral("Meld");
        case UnknownMode:
            break;
    }
    return QStringLiteral("Unknown");
}

bool SetStateSpec::parseAbility(const CardFace *face, const ScriptAbility &line, SetStateSpec &out)
{
    if (!line.isValid() || (line.api != QLatin1String("SetState") && line.api != QLatin1String("Meld"))) {
        return false;
    }
    out = SetStateSpec();
    out.kind = line.kind;
    const bool isMeld = line.api == QLatin1String("Meld");
    out.modeText = line.param(QStringLiteral("Mode")).trimmed();
    // `NewState$ FaceDown` (no Mode$) is Forge's other spelling of turning the permanent face down.
    if (out.modeText.isEmpty() && line.param(QStringLiteral("NewState")).trimmed() == QLatin1String("FaceDown")) {
        out.modeText = QStringLiteral("TurnFaceDown");
    }
    if (isMeld) {
        out.mode = Meld;
    } else if (out.modeText == QLatin1String("Transform")) {
        out.mode = Transform;
    } else if (out.modeText == QLatin1String("Flip")) {
        out.mode = Flip;
    } else if (out.modeText == QLatin1String("TurnFaceUp")) {
        out.mode = TurnFaceUp;
    } else if (out.modeText == QLatin1String("TurnFaceDown")) {
        out.mode = TurnFaceDown;
    } else if (out.modeText == QLatin1String("Specialize")) {
        out.mode = Specialize;
    } else if (out.modeText == QLatin1String("Unspecialize")) {
        out.mode = Unspecialize;
    } else {
        out.reasons.append(QStringLiteral("mode:") +
                           (out.modeText.isEmpty() ? QStringLiteral("missing") : out.modeText));
    }

    out.defined = line.param(QStringLiteral("Defined")).trimmed();
    out.validTgts = line.param(QStringLiteral("ValidTgts")).trimmed();
    if (!out.validTgts.isEmpty()) {
        out.tgts = ValidSelector::parse(out.validTgts);
        out.target = Targeted;
        for (const QString &part : out.tgts.unsupported) {
            out.reasons.append(QStringLiteral("valid:") + part);
        }
    } else if (out.defined.isEmpty() || out.defined == QLatin1String("Self")) {
        out.target = Self;
    } else if (out.defined == QLatin1String("Targeted") || out.defined == QLatin1String("ParentTarget")) {
        out.target = Targeted;
    } else {
        // Enchanted, Equipped and Remembered are read by the server's Defined$ resolver (TARGETS-NONE-2).
        out.target = Other;
        const DefinedSpec named = DefinedSpec::parse(out.defined);
        if (!named.isSupported() || named.kind == DefinedSpec::Self ||
            !named.reasons(QStringLiteral("SetState"), true).isEmpty()) {
            out.reasons.append(QStringLiteral("defined:") + out.defined);
        }
    }
    if (isMeld && !out.defined.isEmpty()) {
        out.reasons.append(QStringLiteral("param:Meld.Defined"));
    }

    if (line.kind == QLatin1String("AB")) {
        out.costText = line.param(QStringLiteral("Cost")).trimmed();
        out.cost = Cost::parse(out.costText);
        // `XMin<N>` (X can't be zero) is read as the cost's X bound; the cost itself is paid by the activator.
        QStringList unread;
        for (const QString &token : out.cost.unknownTokens) {
            const bool xMinToken = token.startsWith(QLatin1String("XMin")) && out.cost.xMin > 0 &&
                                   out.cost.mana.xCount() > 0 && token.mid(4) == QString::number(out.cost.xMin);
            if (!xMinToken) {
                unread.append(token);
            }
        }
        if (!unread.isEmpty()) {
            out.reasons.append(QStringLiteral("cost:unknown"));
        }
    }

    static const QSet<QString> handled = {"Mode",
                                          "Defined",
                                          "ValidTgts",
                                          "Cost",
                                          "SorcerySpeed",
                                          "Choices",
                                          "ActivationLimit",
                                          "Optional",
                                          "RememberChanged",
                                          "SubAbility",
                                          "ConditionPresent",
                                          "ConditionCompare",
                                          "ConditionZone",
                                          "ConditionDefined",
                                          "ConditionCheckSVar",
                                          "ConditionSVarCompare",
                                          "TargetMin",
                                          "TargetMax",
                                          "Name",
                                          "Primary",
                                          "Secondary",
                                          "SecondaryType",
                                          "Tapped",
                                          "Attacking",
                                          "NewState",
                                          "Mandatory",
                                          "RevealFirst",
                                          "ValidNewFace",
                                          "TurnUpStage",
                                          "TurnUpCtrl"};
    // CheckSVar$ / SVarCompare$ on an activated ability is its activation condition, measured and enforced by the
    // server when it is activated. On any other link nothing reads it, so it stays manual.
    const bool activationGate = line.kind == QLatin1String("AB") && line.has(QStringLiteral("CheckSVar"));
    for (const auto &[key, rawValue] : line.params) {
        const QString value = rawValue.trimmed();
        if (key == QLatin1String("NewState")) {
            if (value != QLatin1String("FaceDown") || line.has(QStringLiteral("Mode"))) {
                out.reasons.append(QStringLiteral("param:SetState.NewState"));
            }
        } else if (key == QLatin1String("Mandatory")) {
            // A pick that is not optional already asks for exactly one (Optional$ is the only way to decline), so
            // `Mandatory$ True` says what the server does. False would make the pick optional: stays manual.
            if (value != QLatin1String("True")) {
                out.reasons.append(QStringLiteral("param:SetState.Mandatory"));
            }
        } else if (key == QLatin1String("RevealFirst")) {
            // Only turning a permanent face up reads it; `False` is the absent default but stays manual (unread).
            out.revealFirst = isTrue(value);
            if (!out.revealFirst || out.mode != TurnFaceUp) {
                out.reasons.append(QStringLiteral("param:SetState.RevealFirst"));
            }
        } else if (key == QLatin1String("ValidNewFace")) {
            // The face-down card's printed face is judged against the selector when the turn-up is planned.
            out.validNewFace = value;
            out.newFaceSelector = ValidSelector::parse(value);
            for (const QString &part : out.newFaceSelector.unsupported) {
                out.reasons.append(QStringLiteral("valid:") + part);
            }
            if (out.mode != TurnFaceUp || value.isEmpty()) {
                out.reasons.append(QStringLiteral("param:SetState.ValidNewFace"));
            }
        } else if (key == QLatin1String("SorcerySpeed")) {
            out.sorcerySpeed = isTrue(value);
        } else if (key == QLatin1String("ActivationLimit")) {
            out.activationLimit = value.toInt();
        } else if (key == QLatin1String("Optional")) {
            out.optional = isTrue(value);
        } else if (key == QLatin1String("RememberChanged")) {
            out.rememberChanged = isTrue(value);
        } else if (key == QLatin1String("SubAbility")) {
            out.subAbility = value;
        } else if (key == QLatin1String("ConditionPresent")) {
            out.condition.present = value;
            out.condition.presentSelector = ValidSelector::parse(value);
        } else if (key == QLatin1String("ConditionCompare")) {
            out.condition.compare = value;
        } else if (key == QLatin1String("ConditionZone")) {
            out.condition.zone = value;
        } else if (key == QLatin1String("ConditionDefined")) {
            out.condition.defined = value;
        } else if (key == QLatin1String("ConditionCheckSVar")) {
            out.condition.checkSVar = value;
        } else if (key == QLatin1String("ConditionSVarCompare")) {
            out.condition.svarCompare = value;
        } else if (key == QLatin1String("Name")) {
            out.meldName = value;
        } else if (key == QLatin1String("Primary")) {
            out.meldPrimary = value;
        } else if (key == QLatin1String("Secondary")) {
            out.meldSecondary = value;
        } else if (key == QLatin1String("TargetMin") || key == QLatin1String("TargetMax")) {
            // TGT-COUNT-BOUNDS: SetState turns every arrowed permanent over, so several arrows are read. The shared
            // reader judges the bounds: an integer pair must make sense, and an amount (`X`, `Count$...`) must be
            // one the face's SVars can count. Without a face the SVars are unknown (the resolve side already has
            // the chosen arrows); the audit judges them with the face.
            if (face) {
                out.reasons.append(targetCountReasons(line, face->svars));
            } else if (isMeld && value != QLatin1String("1") &&
                       !(key == QLatin1String("TargetMin") && value == QLatin1String("0"))) {
                out.reasons.append(QStringLiteral("targets:many"));
            }
        } else if (key == QLatin1String("Choices")) {
            // SETSTATE-CHOICES: `Choices$ <selector>` picks the face-down permanent to turn face up instead of
            // targeting it (Bustle, Ugin's Mastery). Only the turn-up mode has a pick in the server's plan; a
            // transform/flip/turn-down with Choices stays manual. The selector's own unsupported terms stay
            // `valid:<term>`, like a target's.
            out.choices = value;
            out.choicesSelector = ValidSelector::parse(value);
            for (const QString &part : out.choicesSelector.unsupported) {
                out.reasons.append(QStringLiteral("valid:") + part);
            }
            if (out.mode != TurnFaceUp || !out.validTgts.isEmpty() || !out.defined.isEmpty()) {
                out.reasons.append(QStringLiteral("param:SetState.Choices"));
            }
        } else if (key == QLatin1String("FaceDownPower") || key == QLatin1String("FaceDownToughness") ||
                   key == QLatin1String("FaceDownSetType")) {
            // FACEDOWN: the face-down permanent's P/T and extra types (Cyber Conversion). Only turning a permanent
            // face down reads them; the values are judged after the loop.
            if (out.mode != TurnFaceDown) {
                out.reasons.append(QStringLiteral("param:SetState.") + key);
            }
        }
        const bool faceDownKey = key == QLatin1String("FaceDownPower") || key == QLatin1String("FaceDownToughness") ||
                                 key == QLatin1String("FaceDownSetType");
        const bool gateKey = key == QLatin1String("CheckSVar") || key == QLatin1String("SVarCompare");
        if (!handled.contains(key) && !faceDownKey && !(activationGate && gateKey) && !isIgnoredParam(key)) {
            out.reasons.append(QStringLiteral("param:SetState.") + key);
        }
    }
    if (out.mode == TurnFaceDown) {
        // FACEDOWN: P/T both or neither, literal integers, and only the face-down default 2/2 (the server sets no
        // other P/T). The set types are read by the server and must include `Creature`.
        const bool hasPower = line.has(QStringLiteral("FaceDownPower"));
        bool powerOk = false;
        bool toughnessOk = false;
        const int power = line.param(QStringLiteral("FaceDownPower")).trimmed().toInt(&powerOk);
        const int toughness = line.param(QStringLiteral("FaceDownToughness")).trimmed().toInt(&toughnessOk);
        if (hasPower != line.has(QStringLiteral("FaceDownToughness")) ||
            (hasPower && (!powerOk || !toughnessOk || power != 2 || toughness != 2))) {
            out.reasons.append(QStringLiteral("param:SetState.FaceDownPower"));
        }
        if (line.has(QStringLiteral("FaceDownSetType"))) {
            QStringList types = line.param(QStringLiteral("FaceDownSetType")).split(QLatin1Char('&'));
            for (QString &type : types) {
                type = type.trimmed();
            }
            types.removeAll(QString());
            if (!types.contains(QStringLiteral("Creature"))) {
                out.reasons.append(QStringLiteral("param:SetState.FaceDownSetType"));
            } else {
                out.faceDownSetType = types;
            }
        }
    }
    if (isMeld && (out.meldName.isEmpty() || out.meldPrimary.isEmpty() || out.meldSecondary.isEmpty())) {
        out.reasons.append(QStringLiteral("param:Meld.incomplete"));
    }
    if (!isMeld && (line.has(QStringLiteral("Name")) || line.has(QStringLiteral("Primary")) ||
                    line.has(QStringLiteral("Secondary")) || line.has(QStringLiteral("SecondaryType")) ||
                    line.has(QStringLiteral("Tapped")) || line.has(QStringLiteral("Attacking")))) {
        out.reasons.append(QStringLiteral("param:SetState.meldFields"));
    }
    if (activationGate) {
        const StaticCondition gate = StaticCondition::parseParams(line);
        if (!gate.isSupported()) {
            out.reasons.append(gate.reasons);
        } else if (face) {
            out.reasons.append(gate.unmeasurable(face->svars));
        }
    }
    out.reasons.append(out.condition.unsupportedReasons());
    out.reasons.removeDuplicates();
    return true;
}

DayNightKeywords DayNightKeywords::parse(const CardFace &face)
{
    DayNightKeywords k;
    for (const QString &kw : face.keywords) {
        const QString t = kw.trimmed();
        if (t == QLatin1String("Daybound")) {
            k.daybound = true;
        } else if (t == QLatin1String("Nightbound")) {
            k.nightbound = true;
        }
    }
    return k;
}

FaceLayout FaceLayout::of(const CardScript &script)
{
    FaceLayout l;
    l.alternateMode = script.alternateMode;
    for (const CardFace &f : script.faces) {
        l.faceNames.append(f.name);
        const DayNightKeywords k = DayNightKeywords::parse(f);
        l.daybound = l.daybound || k.daybound;
        l.nightbound = l.nightbound || k.nightbound;
    }
    const bool two = script.faces.size() == 2;
    l.doubleFaced =
        two && (script.alternateMode == QLatin1String("DoubleFaced") || script.alternateMode == QLatin1String("Modal"));
    l.flip = two && script.alternateMode == QLatin1String("Flip");
    l.meld = script.alternateMode == QLatin1String("Meld");
    return l;
}

QStringList CardStateChanges::reasons() const
{
    QStringList r;
    for (const SetStateSpec &a : abilities) {
        r.append(a.reasons);
    }
    // A transform needs another face to turn to.
    for (const SetStateSpec &a : abilities) {
        if (a.mode == SetStateSpec::Transform && !layout.doubleFaced) {
            r.append(QStringLiteral("face:Transform.noDoubleFace"));
        } else if (a.mode == SetStateSpec::Flip && !layout.flip) {
            r.append(QStringLiteral("face:Flip.noFlipFace"));
        } else if (a.mode == SetStateSpec::Meld && !layout.meld) {
            r.append(QStringLiteral("face:Meld.noMeldFace"));
        }
    }
    if (layout.daybound != layout.nightbound && !layout.doubleFaced) {
        r.append(QStringLiteral("face:DayNight.unpaired"));
    }
    if ((layout.daybound || layout.nightbound) && !layout.doubleFaced) {
        r.append(QStringLiteral("face:DayNight.noDoubleFace"));
    }
    r.removeDuplicates();
    return r;
}

CardStateChanges CardStateChanges::parse(const CardScript &script)
{
    CardStateChanges out;
    out.layout = FaceLayout::of(script);
    for (int i = 0; i < script.faces.size(); ++i) {
        const CardFace &face = script.faces.at(i);
        out.dayNight.append(DayNightKeywords::parse(face));
        for (const ScriptAbility &line : face.abilities) {
            SetStateSpec spec;
            if (SetStateSpec::parseAbility(&face, line, spec)) {
                out.abilities.append(spec);
                out.faceIndex.append(i);
            }
        }
        QStringList names = face.svars.keys();
        std::sort(names.begin(), names.end());
        for (const QString &name : names) {
            const ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            SetStateSpec spec;
            if (SetStateSpec::parseAbility(&face, line, spec)) {
                out.abilities.append(spec);
                out.faceIndex.append(i);
            }
        }
    }
    return out;
}

} // namespace rules
