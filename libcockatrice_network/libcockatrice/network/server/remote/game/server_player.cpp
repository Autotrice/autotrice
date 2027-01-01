#include "server_player.h"

#include "../server.h"
#include "../server_database_interface.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support_board_eval.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_draw.h"
#include "effect_support_move_verdict.h"
#include "effect_support_offer_lifecycle.h"
#include "effect_support_repeat.h"
#include "effects/library_ledger.h"
#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "libcockatrice/deck_list/tree/inner_deck_list_node.h"
#include "libcockatrice/protocol/pb/card_attributes.pb.h"
#include "libcockatrice/protocol/pb/color.pb.h"
#include "libcockatrice/protocol/pb/move_card_to_zone.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_card.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_counter.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_zone.pb.h"
#include "libcockatrice/utility/card_ref.h"
#include "libcockatrice/utility/playmat_params.h"
#include "resolve_pause.h"
#include "rewind_vote.h"
#include "server_abilities.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_cast_options.h"
#include "server_cast_preview.h"
#include "server_cast_restrictions.h"
#include "server_combat.h"
#include "server_commander_party.h"
#include "server_cost_info.h"
#include "server_counter.h"
#include "server_draft_deck_validation.h"
#include "server_effect_statics.h"
#include "server_enter_copy.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_move_card_struct.h"
#include "server_mutators.h"
#include "server_play_permissions.h"
#include "server_prerelease_deck_validation.h"
#include "server_response_containers.h"
#include "server_rules_support.h"
#include "undo_entries.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMapIterator>
#include <QSet>
#include <QSharedPointer>
#include <QString>
#include <QtGlobal>
#include <algorithm>
#include <google/protobuf/stubs/port.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/deck_list/tree/deck_list_card_node.h>
#include <libcockatrice/deck_list/tree/inner_deck_list_node.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/command_commander_party.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_playmat.pb.h>
#include <libcockatrice/protocol/pb/command_set_sideboard_lock.pb.h>
#include <libcockatrice/protocol/pb/command_set_sideboard_plan.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/context_deck_select.pb.h>
#include <libcockatrice/protocol/pb/context_mulligan.pb.h>
#include <libcockatrice/protocol/pb/context_set_sideboard_lock.pb.h>
#include <libcockatrice/protocol/pb/event_create_counter.pb.h>
#include <libcockatrice/protocol/pb/event_del_counter.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/response_deck_download.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_number.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/commander_pairing.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/player_link_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/utility/color.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <qalgorithms.h>
#include <string>
#include <utility>

class Server_AbstractUserInterface;

Server_Player::Server_Player(Server_Game *_game,
                             int _playerId,
                             const ServerInfo_User &_userInfo,
                             bool _judge,
                             Server_AbstractUserInterface *_userInterface)
    : Server_AbstractPlayer(_game, _playerId, _userInfo, _judge, _userInterface)
{
}

Server_Player::~Server_Player() = default;

int Server_Player::newCounterId() const
{
    int id = 0;
    QMapIterator<int, Server_Counter *> i(counters);
    while (i.hasNext()) {
        Server_Counter *c = i.next().value();
        if (c->getId() > id) {
            id = c->getId();
        }
    }
    return id + 1;
}

void Server_Player::setupZones()
{
    Server_AbstractPlayer::setupZones();

    // This may need to be customized according to the game rules.
    // ------------------------------------------------------------------

    // Create zones
    auto *deckZone = new Server_CardZone(this, ZoneNames::DECK, false, ServerInfo_Zone::HiddenZone);
    addZone(deckZone);
    auto *sbZone = new Server_CardZone(this, ZoneNames::SIDEBOARD, false, ServerInfo_Zone::HiddenZone);
    addZone(sbZone);
    addZone(new Server_CardZone(this, ZoneNames::TABLE, true, ServerInfo_Zone::PublicZone));
    addZone(new Server_CardZone(this, ZoneNames::HAND, false, ServerInfo_Zone::PrivateZone));
    addZone(new Server_CardZone(this, ZoneNames::STACK, false, ServerInfo_Zone::PublicZone));
    addZone(new Server_CardZone(this, ZoneNames::GRAVE, false, ServerInfo_Zone::PublicZone));
    addZone(new Server_CardZone(this, ZoneNames::EXILE, false, ServerInfo_Zone::PublicZone));
    Server_CardZone *commandZone = nullptr;
    if (game->getCommanderRules()) {
        commandZone = new Server_CardZone(this, ZoneNames::COMMAND, false, ServerInfo_Zone::PublicZone);
        addZone(commandZone);
    }

    addCounter(new Server_Counter(0, "life", makeColor(255, 255, 255), 25, game->getStartingLifeTotal()));
    // The five mana counters, ids 1 to 5, in wubrgLowerLetters() order.
    const color manaColors[] = {makeColor(255, 255, 150), makeColor(150, 150, 255), makeColor(150, 150, 150),
                                makeColor(250, 150, 150), makeColor(150, 255, 150)};
    for (int i = 0; i < rules::wubrgLowerLetters().size(); ++i) {
        addCounter(new Server_Counter(i + 1, QString(rules::wubrgLowerLetters().at(i)), manaColors[i], 20, 0));
    }
    addCounter(new Server_Counter(6, "x", makeColor(255, 255, 255), 20, 0));
    addCounter(new Server_Counter(7, "storm", makeColor(255, 150, 30), 20, 0));
    poisonCounterId = -1;
    completedDungeons.clear();
    speedCounterId = -1;
    speedRaisedTurn = -1;
    speedRaisedTo = 0;
    // Every player has a poison counter in every format (CR 122.1f, 704.5c), not only under Commander rules.
    poisonCounterId = createCounter("poison", makeColor(150, 220, 90), 0, nullptr)->getId();

    // ------------------------------------------------------------------

    // Assign card ids and create deck from deck list
    auto insertCardsIntoZone = [this](auto cards, auto *zone) {
        for (auto card : cards) {
            for (int k = 0; k < card->getNumber(); ++k) {
                auto *gameCard = new Server_Card(card->toCardRef(), nextCardId++, 0, 0, zone);
                gameCard->setOwnerPlayerId(getPlayerId());
                gameCard->setFoil(card->getFoil());
                zone->insertCard(gameCard, -1, 0);
            }
        }
    };

    // Cards the deck marks as commanders (one copy each) seed the command zone below.
    QStringList flaggedCommanders;
    for (const auto *node : deck->getCardNodes({DECK_ZONE_MAIN})) {
        if (node->isCommander() && node->getNumber() > 0) {
            flaggedCommanders.append(node->getName());
        }
    }

    insertCardsIntoZone(deck->getCardNodes({DECK_ZONE_MAIN}), deckZone);
    insertCardsIntoZone(deck->getCardNodes({DECK_ZONE_SIDE}), sbZone);

    const QList<MoveCard_ToZone> &sideboardPlan = deck->getCurrentSideboardPlan();
    for (const auto &m : sideboardPlan) {
        const QString startZone = nameFromStdString(m.start_zone());
        const QString targetZone = nameFromStdString(m.target_zone());

        Server_CardZone *start, *target;
        if (startZone == DECK_ZONE_MAIN) {
            start = deckZone;
        } else if (startZone == DECK_ZONE_SIDE) {
            start = sbZone;
        } else {
            continue;
        }
        if (targetZone == DECK_ZONE_MAIN) {
            target = deckZone;
        } else if (targetZone == DECK_ZONE_SIDE) {
            target = sbZone;
        } else {
            continue;
        }

        for (int j = 0; j < start->getCards().size(); ++j) {
            if (start->getCards()[j]->getName() == nameFromStdString(m.card_name())) {
                Server_Card *card = start->getCard(j, nullptr, true);
                target->insertCard(card, -1, 0);
                break;
            }
        }
    }

    if (commandZone) {
        seedCommanderFromDeck(deckZone, sbZone, commandZone, flaggedCommanders);
        if (game->getGameStarted()) {
            // Unconcede: this player's counters were reset, so track the opposing commanders again.
            for (Server_AbstractPlayer *other : game->getPlayers()) {
                auto *opponent = qobject_cast<Server_Player *>(other);
                if (opponent && opponent != this) {
                    for (const Server_Card *commander : opponent->getCommanders()) {
                        addCommanderDamageCounter(commander, opponent, nullptr);
                    }
                }
            }
        }
    }

    seedHiddenAgendas(deckZone, sbZone, commandZone);

    deckZone->shuffle();
}

void Server_Player::seedHiddenAgendas(Server_CardZone *deckZone, Server_CardZone *sbZone, Server_CardZone *commandZone)
{
    // Hidden agenda / Double agenda (CR 717.2): the conspiracy starts face down in the command zone with a card name
    // chosen secretly. The name is stored on the card and never sent to the other players. The server picks it
    // (the deck's most numerous creature, the AI's BestCreatureInComputerDeck rule); a typed pre-game name is manual.
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    const auto agendaCount = [&](const QString &cardName) {
        const rules::CardScriptLibrary::Lookup lookup = library->find(cardName);
        if (!lookup || lookup.script->faces.isEmpty()) {
            return 0;
        }
        for (const QString &keyword : lookup.script->faces.value(qMax(0, lookup.face)).keywords) {
            if (keyword.trimmed().compare(QLatin1String("Hidden agenda"), Qt::CaseInsensitive) == 0) {
                return 1;
            }
            if (keyword.trimmed().compare(QLatin1String("Double agenda"), Qt::CaseInsensitive) == 0) {
                return 2;
            }
        }
        return 0;
    };
    QList<Server_Card *> agendas;
    QHash<QString, int> copies;
    QStringList order;
    for (Server_Card *card : deckZone->getCards()) {
        if (agendaCount(card->getName()) > 0) {
            agendas.append(card);
            continue;
        }
        const rules::CardScriptLibrary::Lookup lookup = library->find(card->getName());
        if (lookup && !lookup.script->faces.isEmpty() &&
            lookup.script->faces.value(qMax(0, lookup.face))
                .types.split(QLatin1Char(' '), Qt::SkipEmptyParts)
                .contains(QStringLiteral("Creature"))) {
            const QString name = library->realName(card->getName());
            if (!copies.contains(name)) {
                order.append(name);
            }
            ++copies[name];
        }
    }
    if (sbZone) {
        for (Server_Card *card : sbZone->getCards()) {
            if (agendaCount(card->getName()) > 0) {
                agendas.append(card);
            }
        }
    }
    if (agendas.isEmpty()) {
        return;
    }
    std::stable_sort(order.begin(), order.end(),
                     [&copies](const QString &a, const QString &b) { return copies.value(a) > copies.value(b); });
    if (!commandZone) {
        commandZone = new Server_CardZone(this, ZoneNames::COMMAND, false, ServerInfo_Zone::PublicZone);
        addZone(commandZone);
    }
    for (Server_Card *agenda : agendas) {
        Server_CardZone *from = agenda->getZone();
        if (!from) {
            continue;
        }
        const int index = from->getCards().indexOf(agenda);
        if (index < 0) {
            continue;
        }
        Server_Card *card = from->getCard(index, nullptr, true);
        // CR 702.106a-b: the conspiracy starts face down in the command zone, so its identity and abilities stay
        // hidden until its owner turns it face up (by hand).
        card->setFaceDown(true);
        commandZone->insertCard(card, -1, 0);
        const int wanted = agendaCount(card->getName());
        QStringList names = order.mid(0, wanted);
        if (!names.isEmpty()) {
            card->setChosenName(names.first());
            card->setChosenNames(names);
            card->setChosenNameSecret(true);
        }
    }
}

namespace
{
/// The controller of the ability resolving @p card: an OptionalDecider$ offer keeps the source's controller for
/// targeting and turn order even though the decider's stack holds the token.
Server_Player *resolverControllerFor(Server_Game *game, const Server_Card *card, Server_Player *stackOwner)
{
    return serverrules::offerAbilityController(game, card, stackOwner);
}

// Commander names a webatrice deck keeps in the last line of its comments, `[webatrice] {"commanders": [...]}`.
// Servatrice's deck upload drops the per-card attribute but keeps the comments, so this is the durable copy.
QStringList commanderNamesFromComments(const QString &comments)
{
    QStringList lines = comments.trimmed().split('\n');
    if (lines.isEmpty()) {
        return {};
    }
    QString last = lines.last().trimmed();
    static const QString prefix = QStringLiteral("[webatrice] ");
    if (last.startsWith(prefix)) {
        last = last.mid(prefix.size());
    } else if (!(lines.size() == 1 && last.startsWith('{'))) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(last.toUtf8());
    QStringList names;
    for (const QJsonValue &value : doc.object().value("commanders").toArray()) {
        if (value.isString() && !value.toString().isEmpty()) {
            names.append(value.toString());
        }
    }
    return names;
}
} // namespace

void Server_Player::seedCommanderFromDeck(Server_CardZone *deckZone,
                                          Server_CardZone *sbZone,
                                          Server_CardZone *commandZone,
                                          const QStringList &flaggedCommanders)
{
    // Commanders come from the deck's own marking: cards flagged as commanders (partners and backgrounds
    // included), else the names in the comments trailer, else the banner card (decks imported from
    // Moxfield/Archidekt or where the player picked one), else the sideboard, where Cockatrice decks
    // conventionally keep the commander (#141). Anything else is designated by moving it into the command
    // zone, which registers it in onCardBeingMoved().
    const auto takeFrom = [](Server_CardZone *zone, const QString &name) -> Server_Card * {
        if (!zone) {
            return nullptr;
        }
        for (int i = 0; i < zone->getCards().size(); ++i) {
            if (zone->getCards()[i]->getName() == name) {
                return zone->getCard(i, nullptr, true);
            }
        }
        return nullptr;
    };
    const auto seedNames = [&](const QStringList &names) {
        bool seeded = false;
        for (const QString &name : names) {
            Server_Card *card = takeFrom(deckZone, name); // one copy per name
            if (!card) {
                card = takeFrom(sbZone, name);
            }
            if (!card) {
                continue;
            }
            commandZone->insertCard(card, -1, 0);
            // At game start Server_Game links opponents once all players are set up. On unconcede the
            // game is already running and the full state is resent afterwards, so link silently now.
            registerCommander(card, nullptr, game->getGameStarted());
            seeded = true;
        }
        return seeded;
    };
    if (seedNames(flaggedCommanders) || seedNames(commanderNamesFromComments(deck->getComments()))) {
        return;
    }
    const QString bannerName = deck->getBannerCard().name;
    if (!bannerName.isEmpty() && seedNames({bannerName})) {
        return;
    }
    seedNames(sideboardCommanderNames(sbZone));
}

QStringList Server_Player::sideboardCommanderNames(const Server_CardZone *sbZone) const
{
    if (!sbZone) {
        return {};
    }
    QStringList names;
    for (const Server_Card *card : sbZone->getCards()) {
        if (!names.contains(card->getName())) {
            names.append(card->getName());
        }
    }
    // One name in the sideboard is the commander (or oathbreaker), whatever it is.
    if (names.size() <= 1) {
        return names;
    }
    // Several: keep the ones whose script says they can lead a deck (legendary creatures and planeswalkers,
    // backgrounds for a partner pair). Without scripts, or when that is still ambiguous, stay manual.
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return {};
    }
    QStringList leaders;
    QStringList companionLeaders;
    for (const QString &name : names) {
        const rules::CardScriptLibrary::Lookup lookup = library->find(name);
        if (!lookup || lookup.script->faces.isEmpty()) {
            continue;
        }
        const rules::CardFace &face = lookup.script->faces.value(qMax(0, lookup.face));
        const QStringList types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (!(types.contains(QStringLiteral("Legendary")) &&
              (types.contains(QStringLiteral("Creature")) || types.contains(QStringLiteral("Planeswalker")) ||
               types.contains(QStringLiteral("Background"))))) {
            continue;
        }
        // Companions are legendary creatures too (#3886). When the sideboard holds a real commander as well, leave
        // the companion out; a companion on its own can still be the commander.
        const bool companion = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &keyword) {
            const QString trimmed = keyword.trimmed();
            return trimmed == QLatin1String("Companion") || trimmed.startsWith(QLatin1String("Companion:"));
        });
        if (companion) {
            companionLeaders.append(name);
        } else {
            leaders.append(name);
        }
    }
    if (leaders.isEmpty()) {
        leaders = companionLeaders;
    }
    return leaders.size() <= 2 ? leaders : QStringList{};
}

QString Server_Player::getPlayerName() const
{
    return QString::fromStdString(userInfo->name());
}

Server_Counter *
Server_Player::createCounter(const QString &name, const color &counterColor, int value, GameEventStorage *ges)
{
    auto *c = new Server_Counter(newCounterId(), name, counterColor, 20, value);
    addCounter(c);

    if (ges) {
        Event_CreateCounter event;
        ServerInfo_Counter *counterInfo = event.mutable_counter_info();
        counterInfo->set_id(c->getId());
        counterInfo->set_name(c->getName().toStdString());
        counterInfo->mutable_counter_color()->CopyFrom(counterColor);
        counterInfo->set_radius(c->getRadius());
        counterInfo->set_count(c->getCount());
        ges->enqueueGameEvent(event, playerId);
    }
    return c;
}

void Server_Player::setCounterValue(Server_Counter *counter, int value, GameEventStorage &ges)
{
    if (counter->setCount(value)) {
        Event_SetCounter event;
        event.set_counter_id(counter->getId());
        event.set_value(counter->getCount());
        ges.enqueueGameEvent(event, playerId);
    }
}

void Server_Player::noticeCommanderPairing(const Server_Card *first, const Server_Card *second, GameEventStorage &ges)
{
    // Advisory: the designation has already happened and stays whatever the answer is.
    if (!game->getAutomateCardEffects()) {
        return;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    const auto faceOf = [library](const Server_Card *card, rules::CardFace &face) {
        const rules::CardScriptLibrary::Lookup lookup = library->find(card->getName());
        if (!lookup || lookup.script->faces.isEmpty()) {
            return false;
        }
        face = lookup.script->faces.value(qMax(0, lookup.face));
        return true;
    };
    rules::CardFace a, b;
    if (!faceOf(first, a) || !faceOf(second, b)) {
        return; // no script for one of them, so there is nothing to judge from
    }
    const rules::CommanderPairResult result = rules::checkCommanderPair(a, b);
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COMMANDER_PAIRING);
    event.set_card_name(effecthandlers::nameOf(second).toStdString());
    event.set_value(result.ok ? 1 : 0);
    event.set_reason((result.ok ? result.rule : result.reason).toStdString());
    ges.enqueueGameEvent(event, playerId);
}

void Server_Player::registerCommander(Server_Card *card, GameEventStorage *ges, bool linkOpponents)
{
    if (card->isCommander() || commanders.contains(card->getSerial())) {
        return;
    }
    card->setCommander(true);
    commanders.append(card->getSerial());
    Server_Counter *tax = createCounter(QString("Tax: %1").arg(card->getName()), makeColor(200, 170, 255), 0, ges);
    commanderTaxCounters.insert(card->getSerial(), tax->getId());
    if (ges && commanders.size() == 2) {
        if (const Server_Card *first = serverrules::findCommanderBySerial(game, commanders.first())) {
            noticeCommanderPairing(first, card, *ges);
        }
    }

    if (!linkOpponents) {
        return;
    }
    for (Server_AbstractPlayer *other : game->getPlayers()) {
        auto *opponent = qobject_cast<Server_Player *>(other);
        if (opponent && opponent != this) {
            opponent->addCommanderDamageCounter(card, this, ges);
        }
    }
}

void Server_Player::unregisterCommander(Server_Card *card, GameEventStorage *ges)
{
    const quintptr serial = card->getSerial();
    if (!commanders.contains(serial)) {
        return;
    }
    commanders.removeAll(serial);
    card->setCommander(false);
    const int taxId = commanderTaxCounters.value(serial, -1);
    if (taxId != -1) {
        removeCounterById(taxId, ges);
    }
    commanderTaxCounters.remove(serial);
    for (Server_AbstractPlayer *other : game->getPlayers()) {
        auto *opponent = qobject_cast<Server_Player *>(other);
        if (opponent && opponent != this) {
            const int damageId = opponent->commanderDamageCounters.value(serial, -1);
            if (damageId != -1) {
                opponent->removeCounterById(damageId, ges);
            }
            opponent->commanderDamageCounters.remove(serial);
        }
    }
}

void Server_Player::removeCounterById(int counterId, GameEventStorage *ges)
{
    Server_Counter *counter = counters.value(counterId, nullptr);
    if (!counter) {
        return;
    }
    counters.remove(counterId);
    delete counter;
    syncRestrictedMana();
    syncPersistentMana();
    for (auto *links : {&commanderTaxCounters, &commanderDamageCounters}) {
        for (auto it = links->begin(); it != links->end();) {
            it = it.value() == counterId ? links->erase(it) : std::next(it);
        }
    }
    for (auto it = detachedCommanderDamage.begin(); it != detachedCommanderDamage.end();) {
        it = it.value() == counterId ? detachedCommanderDamage.erase(it) : std::next(it);
    }
    if (ges) {
        Event_DelCounter event;
        event.set_counter_id(counterId);
        ges->enqueueGameEvent(event, playerId);
    }
}

void Server_Player::addCommanderDamageCounter(const Server_Card *commander,
                                              const Server_Player *owner,
                                              GameEventStorage *ges)
{
    if (getConceded() || commanderDamageCounters.contains(commander->getSerial())) {
        return; // a player who has left has no counters; returning sets them up again
    }
    // Reattach the counter kept from before the owner conceded, if it is still there.
    const QPair<int, QString> key{owner->getPlayerId(), commander->getName()};
    const int detachedId = detachedCommanderDamage.value(key, -1);
    detachedCommanderDamage.remove(key);
    if (detachedId != -1 && counters.contains(detachedId)) {
        commanderDamageCounters.insert(commander->getSerial(), detachedId);
        return;
    }
    Server_Counter *c = createCounter(QString("Cmdr dmg: %1 (%2)").arg(commander->getName(), owner->getPlayerName()),
                                      makeColor(255, 120, 120), 0, ges);
    commanderDamageCounters.insert(commander->getSerial(), c->getId());
}

QList<const Server_Card *> Server_Player::getCommanders() const
{
    QList<const Server_Card *> cards;
    for (const quintptr serial : commanders) {
        // A player who conceded still owns commanders until clearZones() runs, so they are searched too.
        if (const Server_Card *card = serverrules::findCommanderBySerial(game, serial)) {
            cards.append(card);
        }
    }
    return cards;
}

void Server_Player::detachCommanderDamage(const Server_Player *owner)
{
    for (const Server_Card *commander : owner->getCommanders()) {
        if (commanderDamageCounters.contains(commander->getSerial())) {
            detachedCommanderDamage.insert({owner->getPlayerId(), commander->getName()},
                                           commanderDamageCounters.take(commander->getSerial()));
        }
    }
}

bool Server_Player::isCommanderDamageCounter(int counterId) const
{
    return std::any_of(commanderDamageCounters.cbegin(), commanderDamageCounters.cend(),
                       [counterId](int id) { return id == counterId; }) ||
           std::any_of(detachedCommanderDamage.cbegin(), detachedCommanderDamage.cend(),
                       [counterId](int id) { return id == counterId; });
}

bool Server_Player::isGameCounter(int counterId) const
{
    if (counterId == LIFE_COUNTER_ID || counterId == speedCounterId || manaTypeForCounter(counterId) >= 0 ||
        isCommanderDamageCounter(counterId) || commanderTaxCounters.values().contains(counterId)) {
        return false;
    }
    // The storm tally kept beside the mana counters is a display number, not a counter (CR 122.1).
    const Server_Counter *counter = counters.value(counterId, nullptr);
    return counter && counter->getName() != QStringLiteral("storm");
}

void Server_Player::syncRestrictedMana()
{
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        const Server_Counter *counter = counters.value(ManaTapper::counterIdFor(this, rules::ManaPool::letter(i)));
        restrictedLots.clamp(i, counter ? counter->getCount() : 0);
    }
}

int Server_Player::manaTypeForCounter(int counterId) const
{
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        if (ManaTapper::counterIdFor(this, rules::ManaPool::letter(i)) == counterId) {
            return i;
        }
    }
    return -1;
}

void Server_Player::addPersistentMana(int type, int delta)
{
    if (type < 0 || type >= rules::ManaPool::TypeCount) {
        return;
    }
    persistentMana.at(type) = qMax(0, persistentMana.at(type) + delta);
    combatMana.at(type) = qMin(combatMana.at(type), persistentMana.at(type));
}

void Server_Player::addCombatMana(int type, int delta)
{
    if (type < 0 || type >= rules::ManaPool::TypeCount) {
        return;
    }
    combatMana.at(type) = qBound(0, combatMana.at(type) + delta, qMax(0, persistentMana.at(type)));
}

void Server_Player::endCombatMana()
{
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        persistentMana.at(i) = qMax(0, persistentMana.at(i) - combatMana.at(i));
    }
    combatMana = rules::ManaPool{};
}

int Server_Player::takePersistentMana(int type, int spent, int counterBefore, int *combatSpent)
{
    if (combatSpent) {
        *combatSpent = 0;
    }
    if (type < 0 || type >= rules::ManaPool::TypeCount || spent <= 0) {
        return 0;
    }
    const int keep = qMax(0, persistentMana.at(type));
    const int nonPersistent = qMax(0, counterBefore - keep);
    const int fromPersistent = qMin(keep, qMax(0, spent - nonPersistent));
    persistentMana.at(type) = keep - fromPersistent;
    // The combat-bound mana is spent first: it is the part that would expire soonest.
    const int fromCombat = qMin(qMax(0, combatMana.at(type)), fromPersistent);
    combatMana.at(type) -= fromCombat;
    if (combatSpent) {
        *combatSpent = fromCombat;
    }
    return fromPersistent;
}

void Server_Player::syncPersistentMana()
{
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        const Server_Counter *counter = counters.value(ManaTapper::counterIdFor(this, rules::ManaPool::letter(i)));
        persistentMana.at(i) = qMin(persistentMana.at(i), counter ? qMax(0, counter->getCount()) : 0);
        combatMana.at(i) = qMin(combatMana.at(i), persistentMana.at(i));
    }
}

void Server_Player::clearPersistentMana()
{
    persistentMana = rules::ManaPool{};
    combatMana = rules::ManaPool{};
}

bool Server_Player::hasManaToEmpty(int retainedMask) const
{
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        const int counterId = ManaTapper::counterIdFor(this, rules::ManaPool::letter(i));
        const Server_Counter *counter = counters.value(counterId, nullptr);
        if (!counter) {
            continue;
        }
        const int current = counter->getCount();
        if (current <= 0) {
            continue;
        }
        const int keep = (retainedMask & (1 << i)) ? current : qMin(current, qMax(0, persistentMana.at(i)));
        if (current > keep) {
            return true;
        }
    }
    return false;
}

void Server_Player::emptyManaPool(int retainedMask, GameEventStorage &ges, bool manaBurn, int convertTo)
{
    int lost = 0;
    syncRestrictedMana();
    syncPersistentMana();
    ManaRecord record;
    record.kind = ManaRecord::PoolEmptied;
    record.cardName = QStringLiteral("mana pool");
    {
        ManaRecord::Payer own;
        own.playerId = playerId;
        record.payers.append(own);
    }
    const bool converts = convertTo >= 0 && convertTo < rules::ManaPool::TypeCount;
    // Counter id -> net change: what leaves each pool, plus what a conversion adds to the target type.
    QMap<int, int> deltas;
    QList<rules::ManaLot> convertedLots;
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        const int counterId = ManaTapper::counterIdFor(this, rules::ManaPool::letter(i));
        Server_Counter *counter = counters.value(counterId, nullptr);
        if (!counter) {
            continue;
        }
        const int current = counter->getCount();
        // Converting into the same type changes nothing: that mana stays.
        const int keep = converts && i == convertTo  ? current
                         : (retainedMask & (1 << i)) ? current
                                                     : qMin(current, qMax(0, persistentMana.at(i)));
        const int drop = current - keep;
        if (drop <= 0) {
            continue;
        }
        QList<rules::ManaLot> droppedForType;
        const int excess = restrictedLots.total(i) - qMax(0, keep);
        if (excess > 0) {
            const QList<rules::ManaLot> &held = restrictedLots.lots();
            int left = excess;
            for (int idx = held.size() - 1; idx >= 0 && left > 0; --idx) {
                if (held[idx].type != i) {
                    continue;
                }
                const int cut = qMin(left, held[idx].count);
                rules::ManaLot part = held[idx];
                part.count = cut;
                droppedForType.prepend(part);
                left -= cut;
            }
            record.lotsSpent.append(droppedForType);
        }
        // The dropped lots are gone (the counters win); a conversion puts them back under the target type below.
        restrictedLots.clamp(i, keep);
        persistentMana.at(i) = qMin(persistentMana.at(i), keep);
        combatMana.at(i) = qMin(combatMana.at(i), persistentMana.at(i));
        deltas[counterId] -= drop;
        const int targetId = converts ? ManaTapper::counterIdFor(this, rules::ManaPool::letter(convertTo)) : -1;
        if (converts && counters.value(targetId, nullptr)) {
            deltas[targetId] += drop;
            for (rules::ManaLot lot : droppedForType) {
                lot.type = convertTo;
                convertedLots.append(lot);
            }
        } else {
            lost += drop; // no conversion, or none into a type this player has a counter for
        }
    }
    for (auto it = deltas.cbegin(); it != deltas.cend(); ++it) {
        Server_Counter *counter = counters.value(it.key(), nullptr);
        if (!counter || it.value() == 0) {
            continue;
        }
        counter->setCount(counter->getCount() + it.value());
        Event_SetCounter event;
        event.set_counter_id(it.key());
        event.set_value(counter->getCount());
        ges.enqueueGameEvent(event, playerId);
        record.payers.first().counterDeltas[it.key()] = it.value();
    }
    // The converted lots stay restricted under their new type until spent.
    for (const rules::ManaLot &lot : convertedLots) {
        restrictedLots.add(lot);
    }
    record.lotsAdded = convertedLots;
    if (manaBurn && lost > 0) {
        // ManaBurn: the life loss belongs to the same undoable record, so undoing the emptying also gives it back.
        // #1976: the step keeps what it really cost (Bloodletter may double it).
        mutators::changeLife(this, ges, -lost, &record.costSteps(this));
    }
    if (!record.payers.first().counterDeltas.isEmpty()) {
        recordManaAction(record);
    }
}

void Server_Player::onCounterChanged(int counterId, int oldValue, int newValue, GameEventStorage &ges, bool mirrorLife)
{
    // F4-S3: a hand edit of a pool counter. Raising adds free mana; lowering takes free mana first (the lots that no
    // longer fit are dropped, newest first); zero drops them all. This runs for every game, commander rules or not.
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        if (ManaTapper::counterIdFor(this, rules::ManaPool::letter(i)) == counterId) {
            restrictedLots.clamp(i, newValue);
            persistentMana.at(i) = qMin(persistentMana.at(i), qMax(0, newValue));
            combatMana.at(i) = qMin(combatMana.at(i), persistentMana.at(i));
        }
    }
    if (!game->getCommanderRules()) {
        // The poison loss (CR 704.5c) holds in every format; the life and commander-damage notices stay Commander's.
        if (counterId == poisonCounterId) {
            checkLossThresholds(counterId, oldValue, newValue, ges);
        }
        return;
    }
    if (!isCommanderDamageCounter(counterId)) {
        checkLossThresholds(counterId, oldValue, newValue, ges);
        return;
    }

    // Commander damage is also ordinary damage: mirror the change onto life so players track it once.
    // Lowering the tally (fixing a misclick) gives the life back.
    QList<Server_Game::GameLossReason> lossReasons;
    if (Server_Counter *life = mirrorLife ? counters.value(LIFE_COUNTER_ID, nullptr) : nullptr) {
        const int oldLife = life->getCount();
        setCounterValue(life, oldLife - (newValue - oldValue), ges);
        if (life->getCount() < oldLife) {
            noteLifeLost(oldLife - life->getCount(), ges);
        }
        if (oldLife > 0 && life->getCount() <= 0) {
            lossReasons.append(Server_Game::GameLossReason::LifeReachedZero);
        }
    }

    if (oldValue < COMMANDER_DAMAGE_LETHAL && newValue >= COMMANDER_DAMAGE_LETHAL) {
        lossReasons.append(Server_Game::GameLossReason::CommanderDamage);
    }
    if (!lossReasons.isEmpty()) {
        game->playerWouldLose(this, lossReasons, ges);
    }
}

bool Server_Player::hasLethalCommanderDamage() const
{
    return std::any_of(commanderDamageCounters.begin(), commanderDamageCounters.end(), [this](int counterId) {
        const Server_Counter *damage = getCounters().value(counterId, nullptr);
        return damage && damage->getCount() >= COMMANDER_DAMAGE_LETHAL;
    });
}

// Rule 704.5a/c: a player at 0 or less life, or with 10 or more poison counters, would lose. Every such route goes
// through the one loss point, which applies can't-lose shields and held "would lose" bodies before the notice;
// conceding stays the player's call (rules-assisted, not enforced).
void Server_Player::checkLossThresholds(int counterId, int oldValue, int newValue, GameEventStorage &ges)
{
    if (counterId == LIFE_COUNTER_ID && oldValue > 0 && newValue <= 0) {
        game->playerWouldLose(this, Server_Game::GameLossReason::LifeReachedZero, ges);
    } else if (counterId == poisonCounterId && counterId != -1 && oldValue < POISON_LETHAL &&
               newValue >= POISON_LETHAL) {
        game->playerWouldLose(this, Server_Game::GameLossReason::Poisoned, ges);
    }
}

void Server_Player::notifyCommanderZoneChange(const Server_Card *card,
                                              Server_CardZone *targetzone,
                                              GameEventStorage &ges) const
{
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    event.set_card_name(effecthandlers::nameOf(card).toStdString());
    event.set_zone_name(targetzone->getName().toStdString());
    const int position = static_cast<int>(targetzone->getCards().indexOf(const_cast<Server_Card *>(card)));
    if (targetzone->getType() == ServerInfo_Zone::PublicZone) {
        event.set_card_id(card->getId());
        event.set_value(position);
        ges.enqueueGameEvent(event, playerId);
    } else {
        // Hidden/private zones only expose card id and position to the owner.
        Event_GameLogNotice eventPrivate(event);
        eventPrivate.set_card_id(card->getId());
        eventPrivate.set_value(position);
        ges.enqueueGameEvent(eventPrivate, playerId, GameEventStorageItem::SendToPrivate, playerId);
        if (targetzone->getName() == QLatin1String(ZoneNames::DECK)) {
            ges.setLastNoticeShuffleCount(game->libraryShuffleCount(playerId));
        }
        ges.enqueueGameEvent(event, playerId, GameEventStorageItem::SendToOthers);
    }
}

void Server_Player::clearZones()
{
    // Our commanders are about to be deleted: opponents must stop keying their damage counters on them.
    for (Server_AbstractPlayer *other : game->getPlayers()) {
        auto *opponent = qobject_cast<Server_Player *>(other);
        if (opponent && opponent != this) {
            opponent->detachCommanderDamage(this);
        }
    }
    Server_AbstractPlayer::clearZones();
    commanders.clear();
    manaHistory.clear();
    companionActionUsed = false; // its payment was in the history
    refusedManaUndo.reset();
    restrictedLots.clear();
    commanderTaxCounters.clear();
    commanderDamageCounters.clear();
    detachedCommanderDamage.clear();
    poisonCounterId = -1;
    completedDungeons.clear();
    for (Server_Counter *counter : counters) {
        delete counter;
    }
    counters.clear();

    lastDrawList.clear();
    drawOffers.clear();
    miracleCasts.clear();
    deferredMiracles.clear();
    madnessQueue.clear();
}

void Server_Player::addCounter(Server_Counter *counter)
{
    counters.insert(counter->getId(), counter);
}

namespace
{
/// EMPTY-LIBRARY: a card whose replacement might turn a draw from an empty library into something else, or nullptr:
/// a face-up battlefield permanent or an effect with a Draw line, or a card in the library owner's graveyard with
/// Dredge. Deliberately wider than the monarch's check (any Draw line counts): the notice stays out when unsure.
const Server_Card *drawReplacerNear(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *drawer)
{
    for (Server_Player *controller : serverrules::livePlayers(game)) {
        for (const Server_Card *card : serverrules::permanentsOf(controller)) {
            if (card->getFaceDown() || card->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, card);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (line.api == QLatin1String("Draw") || line.api == QLatin1String("DrawCards")) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                    if (spec.kind != rules::ReplacementSpec::DrawAmountLine &&
                        spec.kind != rules::ReplacementSpec::Inert) {
                        return card;
                    }
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &line : source.lines) {
            if (line.api == QLatin1String("Draw") || line.api == QLatin1String("DrawCards")) {
                return source.card;
            }
        }
    }
    const Server_CardZone *graveyard = drawer->getZones().value(ZoneNames::GRAVE);
    for (const Server_Card *card : graveyard ? graveyard->getCards() : QList<Server_Card *>()) {
        const rules::CardFace *face = serverrules::faceOf(library, card);
        for (const QString &keyword : face ? face->keywords : QStringList()) {
            if (keyword.startsWith(QLatin1String("Dredge:"))) {
                return card;
            }
        }
    }
    return nullptr;
}
} // namespace

Response::ResponseCode Server_Player::drawCards(GameEventStorage &ges, int number, bool announceEmptyLibrary)
{
    // CANT-ACTION: `Mode$ CantDraw` replaces draws (a "skip that draw"): a player it covers draws none, or only up to
    // its DrawLimit$ for the turn. The count comes from the turn history, so a limit is per turn and per player.
    if (const int limit = serverrules::drawLimit(this); limit >= 0 && number > 0) {
        const int drawn = game->getTurnHistory() ? game->getTurnHistory()->drawn.value(playerId, 0) : 0;
        number = qBound(0, limit - drawn, number);
    }
    Server_CardZone *deckZone = zones.value(ZoneNames::DECK);
    Server_CardZone *handZone = zones.value(ZoneNames::HAND);
    if (deckZone->getCards().size() < number) {
        // CR 704.5b, 121.4: asking for more than the library holds loses the game, once per draw call. The loss goes
        // through the one loss point (which applies shields and held "would lose" bodies); a draw replacement that
        // may change this draw still leaves the loss to the players.
        if (announceEmptyLibrary && game->getGameStarted()) {
            const rules::CardScriptLibrary *library =
                game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            const Server_Card *replacer = library ? drawReplacerNear(game, *library, this) : nullptr;
            if (replacer) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:empty-library-draw"), replacer->getName(), {},
                                       QStringLiteral("Draw"), QStringLiteral("a replacement may change this draw"),
                                       QStringLiteral("drawCards"));
            } else {
                game->playerWouldLose(this, Server_Game::GameLossReason::Milled, ges);
            }
        }
        number = deckZone->getCards().size();
    }

    Event_DrawCards eventOthers;
    eventOthers.set_number(number);
    Event_DrawCards eventPrivate(eventOthers);

    // DRAW-FROM-BOTTOM: a DrawFromBottom static naming this player (Lantern of Undersight, River Song) draws from the
    // bottom of the library instead of the top.
    const bool fromBottom = serverrules::drawsFromBottom(this);
    QList<const Server_Card *> drawnCommanders;
    for (int i = 0; i < number; ++i) {
        Server_Card *card = deckZone->getCard(fromBottom ? deckZone->getCards().size() - 1 : 0, nullptr, true);
        handZone->insertCard(card, -1, 0);
        lastDrawList.append(card->getId());
        game->noteCardDrawn(card);
        if (game->getCommanderRules() && card->isCommander() && ownsCommander(card)) {
            drawnCommanders.append(card);
        }

        ServerInfo_Card *cardInfo = eventPrivate.add_cards();
        cardInfo->set_id(card->getId());
        cardInfo->set_name(card->getName().toStdString());
        cardInfo->set_provider_id(card->getProviderId().toStdString());
    }

    ges.enqueueGameEvent(eventPrivate, playerId, GameEventStorageItem::SendToPrivate, playerId);
    ges.enqueueGameEvent(eventOthers, playerId, GameEventStorageItem::SendToOthers);

    for (const Server_Card *commander : drawnCommanders) {
        notifyCommanderZoneChange(commander, handZone, ges);
    }

    game->noteCardsDrawn(playerId, number);
    if (number > 0) {
        if (!fromBottom) {
            revealTopCardIfNeeded(deckZone, ges); // the card that left is the top one; a bottom draw reveals nothing
        }
        int currentKnownCards = deckZone->getCardsBeingLookedAt();
        deckZone->setCardsBeingLookedAt(currentKnownCards - number);
    }

    return Response::RespOk;
}

ResolveUndoStep Server_Player::drawCardsWithUndo(GameEventStorage &ges,
                                                 int number,
                                                 QList<ResolveUndoStep> *undoSteps,
                                                 GameEventStorage *miracleGes)
{
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    QSet<int> before;
    if (hand) {
        for (const Server_Card *card : hand->getCards()) {
            before.insert(card->getId());
        }
    }
    drawCards(ges, number);
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Draw;
    step.playerId = playerId;
    if (hand) {
        for (const Server_Card *card : hand->getCards()) {
            if (!before.contains(card->getId())) {
                step.drawnCardIds.append(card->getId());
            }
        }
    }
    if (!step.drawnCardIds.isEmpty()) {
        if (undoSteps) {
            undoSteps->append(step);
        }
        noteDrawEvents(step.drawnCardIds.size(), miracleGes);
    }
    return step;
}

namespace
{
/// KW-FORETELL: what the board's foretell statics say for @p player foretelling a card.
/// `Mode$ ForetellAnyTurn | ValidPlayer$ You` lets them foretell on any turn (Cosmos Charger), and a
/// `Mode$ ReduceCost|RaiseCost` static naming `Static.Foretelling` (ValidSpell) or `Type$ Foretell` changes the {2}.
struct ForetellStatics
{
    bool anyTurn = false;
    int reduce = 0;       ///< generic mana taken off the {2}
    int raise = 0;        ///< generic mana added
    bool unknown = false; ///< a matching static the server can't price: pay the cost by hand
};

/// What the board's `ValidSpell$ Static.Plotting` statics say about plotting a card for @p player (Doc Aurlock).
struct PlotStatics
{
    QList<rules::CostModifier> mods; ///< the statics that price this plot, ready for applyCostModifiers
    bool unknown = false;            ///< a matching static the server can't price: pay the cost by hand
    QStringList names;               ///< the permanents whose statics changed (or could change) the cost
};

PlotStatics specialActionStaticsFor(Server_Game *game,
                                    const rules::CardScriptLibrary &library,
                                    const Server_Player *player,
                                    rules::SpellAbilityFacts::SpecialAction action,
                                    const char *word)
{
    PlotStatics out;
    rules::SpellAbilityFacts plotting;
    plotting.isSpecialAction = true;
    plotting.specialAction = action;
    for (const Server_Player *participant : serverrules::livePlayers(game)) {
        const Server_CardZone *table = participant->getZones().value(ZoneNames::TABLE, nullptr);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || !serverrules::exists(permanent)) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &st : face->statics) {
                if (!rules::PlayerLinkSpec(st).validSpell().contains(QLatin1String(word))) {
                    continue;
                }
                if (!rules::effectZoneNames(st, QStringLiteral("Battlefield"))) {
                    continue;
                }
                const rules::CostModifier mod = rules::CostModifier::parse(st, face->svars);
                if (mod.applies != rules::CostModifier::Applies::SpecialAction ||
                    mod.validSpellSelector.matches(plotting) != rules::Match::Yes) {
                    continue;
                }
                const bool activatorApplies =
                    mod.activator == rules::CostModifier::Activator::Any ||
                    (mod.activator == rules::CostModifier::Activator::You && participant == player) ||
                    (mod.activator == rules::CostModifier::Activator::Opponent && participant != player);
                const bool unreadable = !mod.isSupported() || mod.activator == rules::CostModifier::Activator::Other ||
                                        mod.activator == rules::CostModifier::Activator::Remembered ||
                                        mod.activator == rules::CostModifier::Activator::EnchantedBy ||
                                        mod.condition.conditional || mod.counted ||
                                        mod.tally != rules::CostModifier::Tally::None || !mod.colors.isEmpty() ||
                                        !mod.addMana.isEmpty() || !mod.extraParts.isEmpty() ||
                                        (!mod.validCardText.isEmpty() && mod.validCardText != QLatin1String("Card"));
                if (unreadable) {
                    out.unknown = true;
                    out.names.append(serverrules::publicIdentityOf(permanent).name);
                } else if (activatorApplies) {
                    out.mods.append(mod);
                    out.names.append(serverrules::publicIdentityOf(permanent).name);
                }
            }
        }
    }
    return out;
}

/// PLOT-ZONE (CR 702.170): whether a permanent @p player controls says the top card of their library may be plotted
/// (`Mode$ PlotZone`, Fblthp) and gives it Plot (`AffectedZone$ Library | AddKeyword$ Plot:CardManaCost`). @p face is
/// the card's own face: a `nonLand` selector excludes a land.
bool libraryPlotAllowed(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Server_Player *player,
                        const rules::CardFace &face)
{
    const bool isLand = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Land"));
    for (const Server_Player *participant : serverrules::livePlayers(game)) {
        if (participant != player) {
            continue;
        }
        const Server_CardZone *table = participant->getZones().value(ZoneNames::TABLE, nullptr);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || !serverrules::exists(permanent)) {
                continue;
            }
            const rules::CardFace *host = serverrules::faceOf(library, permanent);
            if (!host) {
                continue;
            }
            bool zoneStatic = false;
            bool grant = false;
            for (const rules::ScriptAbility &st : host->statics) {
                const rules::PlotZoneStatic plotZone = rules::PlotZoneStatic::parse(st);
                zoneStatic = zoneStatic || (plotZone.isSupported() && (!plotZone.nonLand || !isLand));
                grant = grant || rules::LibraryPlotGrant::parse(st).isSupported();
            }
            if (zoneStatic && grant) {
                return true;
            }
        }
    }
    return false;
}

PlotStatics plotStaticsFor(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Player *player)
{
    return specialActionStaticsFor(game, library, player, rules::SpellAbilityFacts::SpecialAction::Plot,
                                   "Static.Plotting");
}

/// `ValidSpell$ Static.Unlock` statics (Inquisitive Glimmer) that price @p player unlocking a Room door.
PlotStatics unlockStaticsFor(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Player *player)
{
    return specialActionStaticsFor(game, library, player, rules::SpellAbilityFacts::SpecialAction::Unlock,
                                   "Static.Unlock");
}

ForetellStatics foretellStaticsFor(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *player)
{
    ForetellStatics out;
    for (Server_Player *participant : serverrules::livePlayers(game)) {
        const Server_CardZone *table = participant->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            continue;
        }
        for (const Server_Card *permanent : table->getCards()) {
            if (permanent->getFaceDown() || !serverrules::exists(permanent)) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &st : face->statics) {
                // Only a static working on the battlefield (or everywhere) applies while its source is there.
                if (!rules::effectZoneNames(st, QStringLiteral("Battlefield"))) {
                    continue;
                }
                if (st.api == QLatin1String("ForetellAnyTurn")) {
                    const QString who = rules::PlayerLinkSpec(st).validPlayer().trimmed();
                    if (who.isEmpty() || who == QLatin1String("Player")) {
                        out.anyTurn = true;
                    } else if (who == QLatin1String("You")) {
                        out.anyTurn = out.anyTurn || participant == player;
                    }
                    continue; // any other player form is not read: the foretell stays on its own turn
                }
                if (st.api != QLatin1String("ReduceCost") && st.api != QLatin1String("RaiseCost")) {
                    continue;
                }
                const bool typeForetell = rules::PlayerLinkSpec(st).type().trimmed() == QLatin1String("Foretell");
                const rules::CostModifier mod = rules::CostModifier::parse(st, face->svars);
                // `ValidSpell$ Static.Foretelling`: the shared spell/ability selector says whether this static prices
                // foretelling. Only a static that names that special action does: a plain "spells cost less" (Helm of
                // Awakening, no ValidSpell or `Spell`) is a spell cost and must not touch the foretell {2}.
                rules::SpellAbilityFacts foretelling;
                foretelling.isSpecialAction = true;
                foretelling.specialAction = rules::SpellAbilityFacts::SpecialAction::Foretell;
                const bool spellForetelling = mod.applies == rules::CostModifier::Applies::SpecialAction &&
                                              mod.validSpellSelector.matches(foretelling) == rules::Match::Yes;
                if (!typeForetell && !spellForetelling) {
                    continue;
                }
                const bool activatorApplies =
                    mod.activator == rules::CostModifier::Activator::Any ||
                    (mod.activator == rules::CostModifier::Activator::You && participant == player) ||
                    (mod.activator == rules::CostModifier::Activator::Opponent && participant != player);
                if (mod.activator == rules::CostModifier::Activator::Remembered ||
                    mod.activator == rules::CostModifier::Activator::EnchantedBy) {
                    out.unknown = true; // a remembered player is only known to an effect's static, not a printed one
                    continue;
                }
                if (!activatorApplies) {
                    continue;
                }
                if (rules::PlayerLinkSpec(st).firstForetell().trimmed() == QLatin1String("True")) {
                    // `FirstForetell$ True`: only the first card foretold each turn. A card already foretold this
                    // turn (its foretell epoch is this turn's) means this is a later one.
                    int already = 0;
                    if (const Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE, nullptr)) {
                        for (const Server_Card *foretold : exile->getCards()) {
                            if (foretold->getForetoldEpoch() == game->getTurnEpoch()) {
                                ++already;
                            }
                        }
                    }
                    if (already > 0) {
                        continue;
                    }
                }
                bool unreadable = mod.activator == rules::CostModifier::Activator::Other || mod.condition.conditional ||
                                  mod.counted || mod.tally != rules::CostModifier::Tally::None ||
                                  !mod.colors.isEmpty() || !mod.addMana.isEmpty() || !mod.extraParts.isEmpty() ||
                                  (!mod.validCardText.isEmpty() && mod.validCardText != QLatin1String("Card"));
                for (const QString &reason : mod.reasons) {
                    // The foretelling filter itself is what this scan reads; everything else is still unread.
                    unreadable = unreadable || (!reason.startsWith(QLatin1String("validSpell:")) &&
                                                !reason.startsWith(QLatin1String("type:")));
                }
                if (unreadable) {
                    out.unknown = true;
                } else if (mod.kind == rules::CostModifier::Kind::Reduce) {
                    out.reduce += mod.amount;
                } else {
                    out.raise += mod.amount;
                }
            }
        }
    }
    return out;
}

/// KW-FORETELL: the foretell cost a hand grant gives @p face (Dream Devourer / Edgin, Larcenous Lutenist: "its foretell
/// cost is equal to its mana cost reduced by {2}"), nothing when no static grants Foretell. A grant that names a cost
/// is read as written. A reduced cost of {0} (a {1} or {2} card) is a cost too: it is written `0`, because an empty
/// string means no grant.
std::optional<QString> grantedForetellCostText(const GrantedKeywords &granted, const rules::CardFace &face)
{
    for (const QString &line : granted.keywords) {
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(line);
        if (spec.kind != rules::AltCastSpec::Foretell) {
            continue;
        }
        rules::ManaCost mana;
        if (line.section(QLatin1Char(':'), 1).trimmed().isEmpty()) {
            // A bare `Foretell`: the mana cost reduced by {2}. Only generic mana is reduced (CR 118.7a).
            mana = rules::ManaCost::parse(face.manaCost);
            if (mana.noCost || !mana.valid || mana.shards.isEmpty()) {
                return std::nullopt;
            }
            int left = 2;
            for (rules::ManaShard &shard : mana.shards) {
                if (shard.kind != rules::ManaShard::Generic || left <= 0) {
                    continue;
                }
                const int take = qMin(shard.generic, left);
                shard.generic -= take;
                shard.text = QString::number(shard.generic);
                left -= take;
            }
            mana.shards.removeIf([](const rules::ManaShard &shard) {
                return shard.kind == rules::ManaShard::Generic && shard.generic == 0;
            });
        } else {
            if (!spec.isSupported()) {
                continue;
            }
            mana = spec.cost.mana;
        }
        QStringList parts;
        for (const rules::ManaShard &shard : mana.shards) {
            parts << shard.text;
        }
        return parts.isEmpty() ? QStringLiteral("0") : parts.join(QLatin1Char(' '));
    }
    return std::nullopt;
}

/// KW-FORETELL: whether @p card can be foretold from @p handZone, and the foretell cost a hand grant gives it.
/// Reads a face-down card after the move as it was in hand, where the grant applied.
struct ForetellHandInfo
{
    bool foretellable = false;
    std::optional<QString> grantedCost;
};

ForetellHandInfo foretellHandInfoOf(Server_Game *game,
                                    const rules::CardScriptLibrary &library,
                                    Server_Card *card,
                                    const Server_CardZone *handZone,
                                    const rules::CardFace &face)
{
    ForetellHandInfo info;
    if (rules::AltCastSpec::firstSupported(face, rules::AltCastSpec::Foretell).kind == rules::AltCastSpec::None) {
        const bool faceDown = card->getFaceDown();
        card->setFaceDown(false);
        const GrantedKeywords granted = grantedHandKeywordsOf(game, library, card, handZone);
        card->setFaceDown(faceDown);
        info.grantedCost = grantedForetellCostText(granted, face);
    }
    info.foretellable =
        rules::AltCastSpec::firstSupported(face, rules::AltCastSpec::Foretell).kind != rules::AltCastSpec::None ||
        info.grantedCost.has_value();
    return info;
}
} // namespace

void Server_Player::onCardsMoved(GameEventStorage &ges,
                                 const QList<Server_Card *> &movedCards,
                                 Server_CardZone *startzone,
                                 Server_CardZone *targetzone)
{
    if (!game->getCommanderRules() || startzone == targetzone) {
        return;
    }
    // A commander going to a graveyard, exile, hand or library may return to the command zone instead
    // (rule 903.9). Emitted after the full batch so every card's move event has landed and library
    // positions are final.
    static const QSet<QString> returnableZones = {ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::HAND, ZoneNames::DECK};
    if (!returnableZones.contains(targetzone->getName())) {
        return;
    }
    auto *targetOwner = qobject_cast<Server_Player *>(targetzone->getPlayer());
    if (!targetOwner) {
        return;
    }
    QList<const Server_Card *> arrived;
    for (const Server_Card *card : movedCards) {
        arrived.append(card);
        // KW-MUTATE (CR 903.9a applies to each card): a merged permanent that just left the battlefield also put its
        // components here; only the card that was on the battlefield is in movedCards.
        const Server_Card::DepartedMerge &split = card->departedMerge;
        if (startzone->getName() == ZoneNames::TABLE && split.zone == targetzone->getName() &&
            split.hostChanges == card->getZoneChanges()) {
            for (const Server_Card *component : targetzone->getCards()) {
                if (split.newIds.contains(component->getId())) {
                    arrived.append(component);
                }
            }
        }
    }
    for (const Server_Card *card : std::as_const(arrived)) {
        if (card->isCommander() && targetOwner->ownsCommander(card)) {
            targetOwner->notifyCommanderZoneChange(card, targetzone, ges);
        }
    }
}

void Server_Player::onCardBeingMoved(GameEventStorage &ges,
                                     const MoveCardStruct &cardStruct,
                                     Server_CardZone *startzone,
                                     Server_CardZone *targetzone,
                                     bool undoingDraw)
{
    Server_AbstractPlayer::onCardBeingMoved(ges, cardStruct, startzone, targetzone, undoingDraw);

    Server_Card *card = cardStruct.card;

    // Special actions (plot, foretell, companion) and commander casts are applied by applyMoveCardIntent() only
    // when the command carries the matching explicit intent; moving a card never guesses one from its zones.
    // Automated card effects: remember cards that enter this player's own battlefield by their own move, so
    // the command handler can offer their enters-the-battlefield triggers once the whole move is done.
    if (game->getAutomateCardEffects() && targetzone->getName() == ZoneNames::TABLE &&
        startzone->getName() != ZoneNames::TABLE && targetzone->getPlayer() == this && !card->getFaceDown() &&
        !card->getDestroyOnZoneChange() && !card->isOfferedTrigger()) {
        game->noteEntered(card);
    }

    // Cast info: where a card came onto a stack from and the commander tax it owed before the cast's tax bump (the
    // explicit cast intent handler / noteCommanderCast). Reordering within a stack keeps it; leaving the stack clears
    // it.
    if (targetzone->getName() == ZoneNames::STACK && startzone->getName() != ZoneNames::STACK) {
        int taxOwed = 0;
        auto *taxOwner = qobject_cast<Server_Player *>(startzone->getPlayer());
        if (game->getCommanderRules() && card->isCommander() && startzone->getName() == ZoneNames::COMMAND &&
            taxOwner) {
            if (const Server_Counter *tax =
                    taxOwner->counters.value(taxOwner->getCommanderTaxCounterId(card), nullptr)) {
                taxOwed = tax->getCount();
            }
        }
        card->setCastInfo(startzone->getName(), taxOwed); // X and the kicker were reset by resetOnZoneChange
        // CAST-OPTION: every route onto the stack stores the cast option; the chosen option replaces it.
        if (!card->isOfferedTrigger() && !card->isOfferedAbility()) {
            if (game->getAutomateCardEffects() && game->getRoom() && game->getRoom()->getServer() &&
                game->getRoom()->getServer()->getCardScriptLibrary()) {
                serverrules::storeDefaultCastOption(game, game->getRoom()->getServer()->getCardScriptLibrary(), this,
                                                    card, startzone->getName());
            } else {
                card->setCastOption(QStringLiteral("normal"));
            }
        }
        // CS6: a `ForgetOnCast$` effect this player runs binds to the first spell it matches, before any cost is
        // priced.
        if (game->getAutomateCardEffects() && !restoringSpell && targetzone->getPlayer() == this &&
            !card->getFaceDown() && !card->getDestroyOnZoneChange() && !card->isOfferedTrigger() &&
            !card->isOfferedAbility()) {
            if (const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary()) {
                serverrules::bindForgetOnCast(game, *library, this, card);
            }
        }
        // CS4: main phases are 3 and 9; the caster is the player whose stack it lands on.
        card->setCastInOwnMainPhase(game->turn().getActivePlayer() == getPlayerId() &&
                                    (game->turn().getActivePhase() == 3 || game->turn().getActivePhase() == 9));
        // Automated card effects: a card cast from its owner's hand, command zone, graveyard, library or exile may set
        // off "whenever a spell is cast" triggers; they are offered once the command is done. A face-down cast, and
        // anything a script does not describe, offers nothing that names it.
        const QString origin = startzone->getName();
        const bool isCastOrigin = origin == ZoneNames::HAND || origin == ZoneNames::COMMAND ||
                                  origin == ZoneNames::GRAVE || origin == ZoneNames::DECK || origin == ZoneNames::EXILE;
        // CAST-OTHERS: the caster is the player whose stack it lands on, not the owner of the zone it came from.
        // A face-down cast (morph, disguise) is a cast too (CR 702.37c): the event carries the public face-down facts,
        // and the offer side skips the hidden face's own triggers.
        if (game->getAutomateCardEffects() && !restoringSpell && targetzone->getPlayer() == this && isCastOrigin &&
            !card->getDestroyOnZoneChange() && !card->isOfferedTrigger()) {
            if (const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary()) {
                if (const QString why = serverrules::castRestriction(game, *library, getPlayerId(), card, origin);
                    !why.isEmpty()) {
                    // CAST-RESTRICT: advisory (manual play always works); the spell stays on the stack.
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::CAST_RESTRICTED);
                    notice.set_card_id(card->getId());
                    if (!card->getFaceDown()) { // #1986: a face-down spell's name stays hidden
                        notice.set_card_name(effecthandlers::nameOf(card).toStdString());
                    }
                    notice.set_reason(why.toStdString());
                    game->enqueueRefusal(notice, playerId, nullptr, ges); // the reason says "a face-down spell" itself
                }
                { // SPELLCAST-ORIGINS: a cast from exile (foretell, madness, cascade, discover, adventure), the
                  // graveyard or the library is a cast just like one from hand or the command zone.
                    // MODES-AT-CAST: asked once the command is done. A face-down spell has no modes to choose.
                    if (!card->getFaceDown()) {
                        game->noteCastForChoice(getPlayerId(), card->getId());
                    }
                    TriggerEvent event;
                    event.kind = rules::TriggerSpec::Event::SpellCast;
                    event.subject = card;
                    event.originZone = origin; // F3-10: where the spell was cast from
                    // A face-down spell has no name, text or face to show (CR 708.2): nothing is named.
                    serverrules::applyPublicIdentity(event, card);
                    event.controllerId = getPlayerId();
                    event.turnPlayerId = game->turn().getActivePlayer();
                    event.spell = serverrules::spellFactsOf(*library, card, true);
                    event.eventCmc = event.spell.card.cmcKnown ? event.spell.card.cmc : -1;
                    event.castHistory = game->recordSpellCast(getPlayerId(), event.spell);
                    // KW-STORM (CR 702.40a): every player's spells cast this turn before this one, counted now,
                    // before anything is cast in response (TriggerCount$CurrentStormCount). Unknown once the
                    // history dropped some.
                    if (const auto history = game->getTurnHistory(); history && !history->castsTruncated) {
                        event.eventAmount = int(history->casts.size());
                    }
                    game->noteTriggerEvent(event);
                }
            }
        }
    }

    if (game->getCommanderRules()) {
        // Putting a card into your own command zone designates it as a commander (partners, backgrounds,
        // or a deck without a banner card). Ignore cards already designated as a commander so a stolen
        // commander dropped into an opponent's command zone is not registered twice.
        if (targetzone->getName() == ZoneNames::COMMAND && !card->getDestroyOnZoneChange() && !card->isCommander()) {
            if (auto *owner = qobject_cast<Server_Player *>(targetzone->getPlayer())) {
                owner->registerCommander(card, &ges, true);
            }
        }
    }

    // "Undo draw" should only remain valid if the just-drawn card stays within the user's hand (e.g., they only
    // reorder their hand). If a just-drawn card leaves the hand then remove cards before it from the list
    // (Ignore the case where the card is currently being un-drawn.)
    if (startzone->getName() == ZoneNames::HAND && targetzone->getName() != ZoneNames::HAND && !undoingDraw) {
        int index = lastDrawList.lastIndexOf(card->getId());
        if (index != -1) {
            for (int i = 0; i < index; ++i) {
                drawOffers.remove(lastDrawList.at(i)); // their draws can no longer be undone
            }
            lastDrawList.erase(lastDrawList.begin(), lastDrawList.begin() + index);
        }
    }
}

void Server_Player::noteCommanderCast(const Server_Card *card, const Server_CardZone *fromZone, GameEventStorage &ges)
{
    if (!game->getCommanderRules() || !card || !fromZone || !card->isCommander() ||
        fromZone->getName() != ZoneNames::COMMAND) {
        return;
    }
    auto *owner = qobject_cast<Server_Player *>(fromZone->getPlayer());
    if (!owner) {
        return;
    }
    const int taxId = owner->getCommanderTaxCounterId(card);
    if (Server_Counter *tax = owner->counters.value(taxId, nullptr)) {
        owner->setCounterValue(tax, tax->getCount() + COMMANDER_TAX_PER_CAST, ges);
    }
}

Response::ResponseCode
Server_Player::cmdMoveCard(const Command_MoveCard &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    // Capture the cards and their positions before the move: a hidden zone addresses cards by position, and a move
    // may change a card's id. The explicit intent is applied only after the base command succeeded.
    Server_AbstractPlayer *startPlayer = game->getPlayer(cmd.has_start_player_id() ? cmd.start_player_id() : playerId);
    Server_CardZone *startZone =
        startPlayer ? startPlayer->getZones().value(nameFromStdString(cmd.start_zone())) : nullptr;
    Server_AbstractPlayer *targetPlayer = game->getPlayer(cmd.target_player_id());
    Server_CardZone *targetZone =
        targetPlayer ? targetPlayer->getZones().value(nameFromStdString(cmd.target_zone())) : nullptr;
    QList<QPair<Server_Card *, int>> intentCards;
    if (startZone) {
        for (int i = 0; i < cmd.cards_to_move().card_size(); ++i) {
            const CardToMove &entry = cmd.cards_to_move().card(i);
            int position = -1;
            Server_Card *card = startZone->getCard(entry.card_id(), &position);
            if (!card) {
                continue;
            }
            const bool already =
                std::any_of(intentCards.cbegin(), intentCards.cend(),
                            [card](const QPair<Server_Card *, int> &each) { return each.first == card; });
            if (!already) {
                intentCards.append({card, position});
            }
        }
    }

    if (intentCards.isEmpty()) {
        return Server_AbstractPlayer::cmdMoveCard(cmd, rc, ges);
    }
    if (game->getGameStarted() && !conceded) {
        // Check who may move from the start zone before judging the intent: a move of another player's hand or
        // library must be refused by the base command without naming (or confirming) any card it holds.
        const bool mayMoveFromStart =
            startPlayer == this || startZone->getPlayersWithWritePermission().contains(playerId) || isJudge();
        const bool movesBetweenOthers = startPlayer != this && targetPlayer != this && !isJudge();
        if (!mayMoveFromStart || movesBetweenOthers) {
            return Server_AbstractPlayer::cmdMoveCard(cmd, rc, ges);
        }
        if (const QString refusal = moveCardIntentRefusal(cmd, startZone, targetZone); !refusal.isEmpty()) {
            Server_Card *card = intentCards.first().first;
            // A library card is hidden even from its owner until drawn: the reason says enough, never its name or
            // id, so a refused plot cannot be repeated to read the top card.
            const bool named = card && startZone->getName() != ZoneNames::DECK;
            const Event_GameLogNotice notice = gaplog::resolveRefusedNotice(
                named ? card->getId() : -1, named ? effecthandlers::nameOf(card) : QString(),
                card ? startZone->getName() : QString(), refusal, named);
            game->enqueueRefusal(notice, playerId, card, ges);
            return Response::RespContextError;
        }
    }

    const Response::ResponseCode response = Server_AbstractPlayer::cmdMoveCard(cmd, rc, ges);
    if (response == Response::RespOk && startZone && targetZone) {
        applyMoveCardIntent(ges, cmd, startZone, targetZone, intentCards);
    }
    return response;
}

QString Server_Player::moveCardIntentRefusal(const Command_MoveCard &cmd,
                                             Server_CardZone *startzone,
                                             Server_CardZone *targetzone)
{
    const Command_MoveCard::Intent intent = cmd.intent();
    if (intent != Command_MoveCard::INTENT_PLOT && intent != Command_MoveCard::INTENT_FORETELL &&
        intent != Command_MoveCard::INTENT_COMPANION) {
        return {};
    }
    if (!startzone || !targetzone || cmd.cards_to_move().card_size() == 0) {
        return {};
    }
    const QString startName = startzone->getName();
    const QString targetName = targetzone->getName();
    const bool ownMove = startzone->getPlayer() == this && targetzone->getPlayer() == this;
    const bool automation = game->getAutomateCardEffects();
    const rules::CardScriptLibrary *library = game->getRoom() && game->getRoom()->getServer()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;

    for (const CardToMove &entry : cmd.cards_to_move().card()) {
        int position = -1;
        Server_Card *card = startzone->getCard(entry.card_id(), &position);
        if (!card) {
            continue;
        }
        if (intent == Command_MoveCard::INTENT_FORETELL) {
            if (!automation || !library) {
                return QStringLiteral("foretell is not automated in this game");
            }
            if (!ownMove || startName != ZoneNames::HAND || targetName != ZoneNames::EXILE) {
                return QStringLiteral("foretell: the card must move from your hand to your exile");
            }
            if (!entry.face_down()) {
                return QStringLiteral("foretell: the card must be exiled face down");
            }
            if (card->getDestroyOnZoneChange() || card->isOfferedTrigger()) {
                return QStringLiteral("foretell: this card cannot be foretold");
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            if (!choice) {
                return QStringLiteral("foretell: this card's script cannot be read");
            }
            const ForetellHandInfo foretell =
                foretellHandInfoOf(game, *library, card, startzone, choice.script->faces[choice.face]);
            if (!foretell.foretellable) {
                return QStringLiteral("foretell: this card has no foretell cost");
            }
            const ForetellStatics statics = foretellStaticsFor(game, *library, this);
            if (game->turn().getActivePlayer() != playerId && !statics.anyTurn) {
                return QStringLiteral("foretell: only during your own turn");
            }
        } else if (intent == Command_MoveCard::INTENT_PLOT) {
            if (!automation || !library) {
                return QStringLiteral("plot is not automated in this game");
            }
            const bool fromLibraryTop = startName == ZoneNames::DECK && position == 0;
            if (!ownMove || !((startName == ZoneNames::HAND || fromLibraryTop) && targetName == ZoneNames::EXILE)) {
                return QStringLiteral("plot: the card must move from your hand or the top of your library to exile");
            }
            if (entry.face_down()) {
                return QStringLiteral("plot: the card must be exiled face up");
            }
            if (card->getDestroyOnZoneChange() || card->isOfferedTrigger()) {
                return QStringLiteral("plot: this card cannot be plotted");
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            if (!choice) {
                return QStringLiteral("plot: this card's script cannot be read");
            }
            const rules::CardFace &face = choice.script->faces[choice.face];
            rules::AltCastSpec plot = rules::AltCastSpec::firstSupported(face, rules::AltCastSpec::Plot);
            if (fromLibraryTop) {
                plot = rules::AltCastSpec();
                if (!face.manaCost.isEmpty() && libraryPlotAllowed(game, *library, this, face)) {
                    plot.kind = rules::AltCastSpec::Plot;
                    plot.cost = rules::Cost::parse(face.manaCost);
                }
            }
            if (plot.kind == rules::AltCastSpec::None) {
                return fromLibraryTop ? QStringLiteral("plot: the top card of the library cannot be plotted")
                                      : QStringLiteral("plot: this card has no plot cost");
            }
            const int phase = game->turn().getActivePhase();
            if (game->turn().getActivePlayer() != playerId || (phase != 3 && phase != 9) ||
                !game->stack().getStackOrder().isEmpty()) {
                return QStringLiteral("plot: only in your main phase with an empty stack");
            }
        } else if (intent == Command_MoveCard::INTENT_COMPANION) {
            if (!automation || !library) {
                return QStringLiteral("companion is not automated in this game");
            }
            if (!ownMove || startName != ZoneNames::SIDEBOARD || targetName != ZoneNames::HAND) {
                return QStringLiteral("companion: the card must move from your sideboard to your hand");
            }
            if (card->getDestroyOnZoneChange() || card->isOfferedTrigger()) {
                return QStringLiteral("companion: this card cannot be taken");
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            bool isCompanion = false;
            if (choice) {
                for (const QString &keyword : choice.script->faces[choice.face].keywords) {
                    isCompanion = isCompanion || keyword.trimmed() == QLatin1String("Companion") ||
                                  keyword.startsWith(QLatin1String("Companion:"));
                }
            }
            if (!isCompanion) {
                return QStringLiteral("companion: this card has no Companion keyword");
            }
            if (companionActionUsed) {
                return QStringLiteral("companion: the companion action was already used this game");
            }
            const int phase = game->turn().getActivePhase();
            if (game->turn().getActivePlayer() != playerId || (phase != 3 && phase != 9) ||
                !game->stack().getStackOrder().isEmpty()) {
                return QStringLiteral("companion: only in your main phase with an empty stack");
            }
        }
    }
    return {};
}

void Server_Player::applyMoveCardIntent(GameEventStorage &ges,
                                        const Command_MoveCard &cmd,
                                        Server_CardZone *startzone,
                                        Server_CardZone *targetzone,
                                        const QList<QPair<Server_Card *, int>> &cards)
{
    if (!startzone || !targetzone) {
        return;
    }
    const QString startName = startzone->getName();
    const QString targetName = targetzone->getName();
    const Command_MoveCard::Intent intent = cmd.intent();
    const bool automation = game->getAutomateCardEffects();
    const rules::CardScriptLibrary *library = game->getRoom() && game->getRoom()->getServer()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;

    // Explicit cast: a cast starting in the command zone raises commander tax here (or from a Play effect's cast,
    // which calls the same noteCommanderCast()). A client with "play to stack" off still plays the commander to the
    // battlefield as a cast, so an explicit cast intent there counts too.
    if (intent == Command_MoveCard::INTENT_CAST && startName == ZoneNames::COMMAND &&
        (targetName == ZoneNames::STACK || targetName == ZoneNames::TABLE)) {
        for (const auto &[card, originalPosition] : cards) {
            Q_UNUSED(originalPosition);
            if (card && card->isCommander() && card->getZone() == targetzone) {
                noteCommanderCast(card, startzone, ges);
            }
        }
    }

    // KW-FORETELL (CR 702.143): only the explicit Foretell action foretells a card. The move itself is never guessed
    // to be foretell; the {2} (reduced by Static.Foretelling statics) is spent from the pool when it can be paid one
    // way, otherwise a notice says to pay it by hand. Command_UndoMana refunds it and returns the card to hand.
    if (automation && library && intent == Command_MoveCard::INTENT_FORETELL) {
        for (const auto &[card, originalPosition] : cards) {
            Q_UNUSED(originalPosition);
            if (!card || card->getZone() != targetzone || startName != ZoneNames::HAND ||
                targetName != ZoneNames::EXILE || startzone->getPlayer() != this || targetzone->getPlayer() != this ||
                !card->getFaceDown() || card->getDestroyOnZoneChange() || card->isOfferedTrigger()) {
                continue;
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            if (!choice) {
                continue;
            }
            const rules::CardFace &spellFace = choice.script->faces[choice.face];
            const ForetellHandInfo foretell = foretellHandInfoOf(game, *library, card, startzone, spellFace);
            if (!foretell.foretellable) {
                continue;
            }
            const ForetellStatics statics = foretellStaticsFor(game, *library, this);
            // CR 702.143a: only during your own turn, unless a ForetellAnyTurn static says otherwise.
            if (game->turn().getActivePlayer() != playerId && !statics.anyTurn) {
                continue;
            }
            card->setForetoldEpoch(game->getTurnEpoch());
            card->setForetoldGrantedCost(foretell.grantedCost.value_or(QString()));
            const int amount = qMax(0, 2 + statics.raise - statics.reduce);
            CostPayRequest request;
            request.hasCost = true;
            request.purposeKind = rules::SpendPurpose::Foretell; // a special action (CR 702.143a, 116.2h)
            request.cost = rules::Cost::parse(QString::number(amount));
            const CostPayResult paid = statics.unknown
                                           ? CostPayResult()
                                           : CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
            Event_GameLogNotice notice; // the card is face down: no notice names it
            notice.set_card_id(card->getId());
            notice.set_zone_name(ZoneNames::EXILE);
            if (paid.outcome == CostPayResult::Paid) {
                ManaRecord record = paid.record;
                record.cardId = card->getId();
                record.cardName.clear();
                record.foretoldRecorded = true;
                recordManaAction(record);
                notice.set_notice_type(Event_GameLogNotice::COST_PAID);
                notice.set_value(paid.spend.spend.total());
                notice.set_reason(QStringLiteral("foretold: %1").arg(paid.spend.spend.toString()).toStdString());
            } else {
                QStringList why = texts(paid.issues);
                if (!paid.reason.isEmpty()) {
                    why.prepend(paid.reason);
                }
                if (statics.unknown) {
                    why << QStringLiteral("a foretelling cost change applies");
                    // The server does not price every foretelling cost changer: a coverage gap. Too little mana is the
                    // player's own state, not a gap.
                    gaplog::noteResolveGap(game, QStringLiteral("refused:foretell-cost"), card->getName(),
                                           QStringLiteral("foretell"), {}, why.last(), QStringLiteral("activate"));
                }
                notice = gaplog::resolveRefusedNotice(
                    card->getId(), {}, ZoneNames::EXILE,
                    QStringLiteral("foretold: pay {%1} by hand (%2)").arg(amount).arg(why.join(QStringLiteral("; "))));
            }
            ges.enqueueGameEvent(notice, playerId);
            // Mode$ Foretell: the card really was foretold (it sits face down in exile), whether the {2} was taken
            // from the pool or the notice asked the player to pay it by hand.
            game->notePlayerEvent(rules::TriggerSpec::Event::Foretell, playerId, 1);
        }
    }

    // COMPANION (CR 702.139a): only the explicit "Put companion into hand" action takes the companion action. A card
    // with `K:Companion` is checked by the server, but a plain sideboard -> hand move is never guessed to be it. The
    // {3} is spent from the pool when it can be paid one way; otherwise a notice says to pay it by hand.
    if (automation && library && intent == Command_MoveCard::INTENT_COMPANION) {
        for (const auto &[card, originalPosition] : cards) {
            Q_UNUSED(originalPosition);
            if (!card || card->getZone() != targetzone || startName != ZoneNames::SIDEBOARD ||
                targetName != ZoneNames::HAND || startzone->getPlayer() != this || targetzone->getPlayer() != this ||
                card->getDestroyOnZoneChange() || card->isOfferedTrigger()) {
                continue;
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            bool isCompanion = false;
            if (choice) {
                for (const QString &keyword : choice.script->faces[choice.face].keywords) {
                    isCompanion = isCompanion || keyword.trimmed() == QLatin1String("Companion") ||
                                  keyword.startsWith(QLatin1String("Companion:"));
                }
            }
            if (!isCompanion) {
                continue;
            }
            Event_GameLogNotice notice;
            notice.set_card_id(card->getId());
            notice.set_card_name(effecthandlers::nameOf(card).toStdString());
            notice.set_zone_name(ZoneNames::HAND);
            const auto refuseCompanion = [&notice, card](const QString &reason) {
                notice = gaplog::resolveRefusedNotice(card->getId(), effecthandlers::nameOf(card), ZoneNames::HAND,
                                                      reason, true);
            };
            const int phase = game->turn().getActivePhase(); // the two main phases are 3 and 9
            if (companionActionUsed) {
                refuseCompanion(
                    QStringLiteral("companion action already used this game; nothing was paid for this move"));
            } else if (game->turn().getActivePlayer() != playerId || (phase != 3 && phase != 9) ||
                       !game->stack().getStackOrder().isEmpty()) {
                gaplog::noteResolveGap(
                    game, QStringLiteral("refused:companion-timing"), card->getName(), QStringLiteral("companion"), {},
                    QStringLiteral("not your main phase with an empty stack"), QStringLiteral("activate"));
                refuseCompanion(
                    QStringLiteral("companion: only in your main phase with an empty stack; pay {3} by hand"));
            } else {
                CostPayRequest request;
                request.hasCost = true;
                request.purposeKind = rules::SpendPurpose::Other; // a special action (CR 702.139a, 116.2g)
                request.cost = rules::Cost::parse(QStringLiteral("3"));
                const CostPayResult paid = CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
                if (paid.outcome == CostPayResult::Paid) {
                    companionActionUsed = true;
                    ManaRecord record = paid.record;
                    record.cardId = card->getId();
                    record.cardName.clear();
                    record.companionRecorded = true;
                    recordManaAction(record);
                    notice.set_notice_type(Event_GameLogNotice::COST_PAID);
                    notice.set_value(paid.spend.spend.total());
                    notice.clear_card_id(); // as below: no notice to all names it
                    notice.clear_card_name();
                    notice.set_reason(QStringLiteral("companion: %1").arg(paid.spend.spend.toString()).toStdString());
                } else {
                    QStringList why = texts(paid.issues);
                    if (!paid.reason.isEmpty()) {
                        why.prepend(paid.reason);
                    }
                    gaplog::noteResolveGap(game, QStringLiteral("refused:companion-cost"), card->getName(),
                                           QStringLiteral("companion"), {}, why.join(QStringLiteral("; ")),
                                           QStringLiteral("activate"));
                    refuseCompanion(
                        QStringLiteral("companion: pay {3} by hand (%1)").arg(why.join(QStringLiteral("; "))));
                }
            }
            // Nothing marks the real companion, so this can be a card the others may not know (a wish by hand).
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                game->enqueueRefusal(notice, playerId, card, ges);
            } else {
                ges.enqueueGameEvent(notice, playerId);
            }
        }
    }

    // KW-PLOT (CR 702.170a): only the explicit Plot action plots a card. A card with `K:Plot:<cost>` goes face up from
    // hand to exile, or the top card of the library goes when a PlotZone static allows it, in the owner's main phase
    // with an empty stack. The plot cost is spent from the pool when it can be paid one way; otherwise a notice says
    // to pay it by hand. Command_UndoMana refunds the cost and returns the card.
    if (automation && library && intent == Command_MoveCard::INTENT_PLOT) {
        for (const auto &[card, originalPosition] : cards) {
            const bool fromLibraryTop = startName == ZoneNames::DECK && originalPosition == 0;
            if (!card || card->getZone() != targetzone ||
                !((startName == ZoneNames::HAND || fromLibraryTop) && targetName == ZoneNames::EXILE &&
                  startzone->getPlayer() == this && targetzone->getPlayer() == this && !card->getFaceDown() &&
                  !card->getDestroyOnZoneChange() && !card->isOfferedTrigger())) {
                continue;
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            if (!choice) {
                continue;
            }
            rules::AltCastSpec plot =
                rules::AltCastSpec::firstSupported(choice.script->faces[choice.face], rules::AltCastSpec::Plot);
            if (fromLibraryTop) {
                const rules::CardFace &face = choice.script->faces[choice.face];
                plot = rules::AltCastSpec();
                if (!face.manaCost.isEmpty() && libraryPlotAllowed(game, *library, this, face)) {
                    plot.kind = rules::AltCastSpec::Plot;
                    plot.cost = rules::Cost::parse(face.manaCost);
                }
            }
            const int phase = game->turn().getActivePhase(); // the two main phases are 3 and 9
            if (plot.kind == rules::AltCastSpec::None || game->turn().getActivePlayer() != playerId ||
                (phase != 3 && phase != 9) || !game->stack().getStackOrder().isEmpty()) {
                continue;
            }
            card->setPlottedEpoch(game->getTurnEpoch());
            card->setPlotted(true);
            CostPayRequest request;
            request.hasCost = true;
            request.purposeKind = rules::SpendPurpose::Plot; // a special action (CR 702.170a, 116.2)
            const PlotStatics plotStatics = plotStaticsFor(game, *library, this);
            request.cost = rules::applyCostModifiers(plot.cost, plotStatics.mods);
            const bool costChanges = plotStatics.unknown;
            const CostPayResult paid =
                costChanges ? CostPayResult() : CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
            Event_GameLogNotice notice;
            notice.set_card_id(card->getId());
            notice.set_zone_name(ZoneNames::EXILE);
            if (paid.outcome == CostPayResult::Paid) {
                ManaRecord record = paid.record;
                record.cardId = card->getId();
                record.cardName.clear();
                record.plotRecorded = true;
                record.plotFromLibrary = fromLibraryTop;
                recordManaAction(record);
                notice.set_notice_type(Event_GameLogNotice::COST_PAID);
                notice.set_value(paid.spend.spend.total());
                notice.set_reason(QStringLiteral("plotted: %1").arg(paid.spend.spend.toString()).toStdString());
            } else {
                QStringList why = texts(paid.issues);
                if (!paid.reason.isEmpty()) {
                    why.prepend(paid.reason);
                }
                if (costChanges) {
                    why << QStringLiteral("a plotting cost change applies");
                }
                gaplog::noteResolveGap(game, QStringLiteral("refused:plot-cost"), card->getName(),
                                       QStringLiteral("plot"), {}, why.join(QStringLiteral("; ")),
                                       QStringLiteral("activate"));
                notice = gaplog::resolveRefusedNotice(
                    card->getId(), {}, ZoneNames::EXILE,
                    QStringLiteral("plotted: pay the plot cost by hand (%1)").arg(why.join(QStringLiteral("; "))));
            }
            ges.enqueueGameEvent(notice, playerId);
            game->noteCardEvent(rules::TriggerSpec::Event::BecomesPlotted, card); // Mode$ BecomesPlotted
        }
    }

    // A plain move is never guessed to be a special action or a cast. When its shape could have been one, tell the
    // moving player it was left as a plain move so they can use the action or apply it by hand.
    if (intent == Command_MoveCard::INTENT_NONE) {
        for (const auto &[card, originalPosition] : cards) {
            if (!card || card->getZone() != targetzone) {
                continue;
            }
            const auto tellPlainMove = [this, &ges, card](QString reason) {
                const Event_GameLogNotice notice = gaplog::resolveRefusedNotice(
                    card->getId(), {}, card->getZone() ? card->getZone()->getName() : QString(), reason);
                ges.enqueueGameEvent(notice, playerId, GameEventStorageItem::SendToPrivate, playerId);
            };
            if (game->getCommanderRules() && startName == ZoneNames::COMMAND && card->isCommander()) {
                if (targetName == ZoneNames::STACK) {
                    // Compatibility with clients that do not send an explicit cast intent yet (the web client):
                    // moving a commander from the command zone onto a stack is the legacy cast shape, so keep the
                    // tax until every client sends INTENT_CAST.
                    noteCommanderCast(card, startzone, ges);
                    continue;
                }
                if (targetName == ZoneNames::TABLE) {
                    tellPlainMove(QStringLiteral("manual move: this commander was put onto the battlefield without "
                                                 "being cast, so no commander tax was added; use Cast or add the tax "
                                                 "by hand"));
                    continue;
                }
            }
            if (!automation || !library) {
                continue;
            }
            const bool ownMove = startzone->getPlayer() == this && targetzone->getPlayer() == this;
            if (!ownMove) {
                continue;
            }
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
            if (!choice) {
                continue;
            }
            const rules::CardFace &face = choice.script->faces[choice.face];
            if (startName == ZoneNames::HAND && targetName == ZoneNames::EXILE && card->getFaceDown()) {
                const ForetellHandInfo foretell = foretellHandInfoOf(game, *library, card, startzone, face);
                if (foretell.foretellable) {
                    const ForetellStatics statics = foretellStaticsFor(game, *library, this);
                    if (game->turn().getActivePlayer() == playerId || statics.anyTurn) {
                        tellPlainMove(QStringLiteral("manual move: this face-down card was not foretold; use "
                                                     "Foretell or apply it by hand"));
                    }
                }
                continue;
            }
            if (startName == ZoneNames::SIDEBOARD && targetName == ZoneNames::HAND) {
                bool isCompanion = false;
                for (const QString &keyword : face.keywords) {
                    isCompanion = isCompanion || keyword.trimmed() == QLatin1String("Companion") ||
                                  keyword.startsWith(QLatin1String("Companion:"));
                }
                if (isCompanion) {
                    tellPlainMove(QStringLiteral("manual move: this card was not taken as the companion action; use "
                                                 "Put companion into hand or apply it by hand"));
                }
                continue;
            }
            const bool fromLibraryTop = startName == ZoneNames::DECK && originalPosition == 0;
            if (targetName == ZoneNames::EXILE && !card->getFaceDown() &&
                (startName == ZoneNames::HAND || fromLibraryTop)) {
                rules::AltCastSpec plot = rules::AltCastSpec::firstSupported(face, rules::AltCastSpec::Plot);
                if (fromLibraryTop) {
                    plot = rules::AltCastSpec();
                    if (!face.manaCost.isEmpty() && libraryPlotAllowed(game, *library, this, face)) {
                        plot.kind = rules::AltCastSpec::Plot;
                        plot.cost = rules::Cost::parse(face.manaCost);
                    }
                }
                const int phase = game->turn().getActivePhase();
                if (plot.kind != rules::AltCastSpec::None && game->turn().getActivePlayer() == playerId &&
                    (phase == 3 || phase == 9) && game->stack().getStackOrder().isEmpty()) {
                    tellPlainMove(QStringLiteral("manual move: this card was not plotted; use Plot or plot it by "
                                                 "hand"));
                }
            }
        }
    }
}

Response::ResponseCode
Server_Player::cmdDeckSelect(const Command_DeckSelect &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (game->getGameStarted()) {
        return Response::RespContextError;
    }

    DeckList *newDeck;
    if (cmd.has_deck_id()) {
        try {
            newDeck = game->getRoom()->getServer()->getDatabaseInterface()->getDeckFromDatabase(cmd.deck_id(),
                                                                                                deckOwnerUserId());
        } catch (Response::ResponseCode &r) {
            return r;
        }
    } else {
        newDeck = new DeckList(fileFromStdString(cmd.deck()));
    }

    if (!newDeck) {
        return Response::RespInternalError;
    }
    const Response::ResponseCode verdict = validateDeck(newDeck, rc);
    if (verdict != Response::RespOk) {
        delete newDeck;
        return verdict;
    }
    installDeck(newDeck, ges);

    auto *re = new Response_DeckDownload;
    re->set_deck(deck->writeToString_Native().toStdString());

    rc.setResponseExtension(re);
    return Response::RespOk;
}

int Server_Player::deckOwnerUserId() const
{
    return isTestPlayer() ? getTestPlayerDeckOwnerId() : userInfo->id();
}

Response::ResponseCode Server_Player::validateDeck(DeckList *newDeck, ResponseContainer &rc)
{
    return game->getDeckValidationStrategy()->validate(game, this, newDeck, rc);
}

void Server_Player::installDeck(DeckList *newDeck, GameEventStorage &ges)
{
    // Card art rules apply to playmats as well: never broadcast a DENY-listed
    // printing as a playmat. Stripping keeps the deck selectable while hiding
    // the banned art from all clients.
    const auto deckPlaymat = newDeck->getPlaymat();
    if (!deckPlaymat.card.name.isEmpty()) {
        auto *db = game->getRoom()->getServer()->getDatabaseInterface();
        // Check the truncated values actually broadcast below; the rule columns are varchar(255).
        if (db && !db->isCardArtAllowed(deckPlaymat.card.name.left(MAX_NAME_LENGTH),
                                        deckPlaymat.card.providerId.left(MAX_NAME_LENGTH))) {
            newDeck->setPlaymat({});
        }
    }

    delete deck;
    deck = newDeck;
    sideboardLocked = true;

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_sideboard_locked(true);
    event.mutable_player_properties()->set_deck_hash(deck->getDeckHash().toStdString());
    const auto &playmat = deck->getPlaymat();
    auto *playmatParams = event.mutable_player_properties()->mutable_playmat_params();
    playmatParams->set_card_name(playmat.card.name.left(MAX_NAME_LENGTH).toStdString());
    playmatParams->set_card_provider_id(playmat.card.providerId.left(MAX_NAME_LENGTH).toStdString());
    playmatParams->set_margin_pct_l(playmat.params.marginPctL);
    playmatParams->set_margin_pct_r(playmat.params.marginPctR);
    playmatParams->set_vertical_offset(playmat.params.verticalOffset);
    playmatParams->set_zoom(playmat.params.zoom);
    ges.enqueueGameEvent(event, playerId);

    Context_DeckSelect context;
    context.set_deck_hash(deck->getDeckHash().toStdString());
    context.set_sideboard_size(deck->getSideboardSize());
    if (game->getShareDecklistsOnLoad()) {
        context.set_deck_list(deck->writeToString_Native().toStdString());
    }
    ges.setGameEventContext(context);
}

Response::ResponseCode Server_Player::cmdSetSideboardPlan(const Command_SetSideboardPlan &cmd,
                                                          ResponseContainer & /*rc*/,
                                                          GameEventStorage & /*ges*/)
{
    if (readyStart) {
        return Response::RespContextError;
    }
    if (!deck) {
        return Response::RespContextError;
    }
    if (sideboardLocked) {
        return Response::RespContextError;
    }

    QList<MoveCard_ToZone> sideboardPlan;
    int mainAfterPlan = 0;
    for (const DecklistCardNode *node : deck->getCardNodes({DECK_ZONE_MAIN})) {
        mainAfterPlan += node->getNumber();
    }
    for (int i = 0; i < cmd.move_list_size(); ++i) {
        const MoveCard_ToZone &move = cmd.move_list(i);
        sideboardPlan.append(move);
        mainAfterPlan += (move.target_zone() == DECK_ZONE_MAIN) - (move.start_zone() == DECK_ZONE_MAIN);
    }
    // Sideboarding keeps a prerelease or draft deck inside its pool, but not necessarily at its full size.
    int minMainDeck = Server_PrereleaseDeckValidation::kMinMainDeck;
    if (const auto *draft = dynamic_cast<Server_DraftDeckValidation *>(game->getDeckValidationStrategy())) {
        minMainDeck = draft->minMainDeck();
    }
    const bool poolDeck = dynamic_cast<Server_PrereleaseDeckValidation *>(game->getDeckValidationStrategy()) ||
                          dynamic_cast<Server_DraftDeckValidation *>(game->getDeckValidationStrategy());
    if (poolDeck && mainAfterPlan < minMainDeck) {
        return Response::RespContextError;
    }
    deck->setCurrentSideboardPlan(sideboardPlan);

    return Response::RespOk;
}

Response::ResponseCode Server_Player::cmdSetSideboardLock(const Command_SetSideboardLock &cmd,
                                                          ResponseContainer & /*rc*/,
                                                          GameEventStorage &ges)
{
    if (readyStart) {
        return Response::RespContextError;
    }
    if (!deck) {
        return Response::RespContextError;
    }
    if (sideboardLocked == cmd.locked()) {
        return Response::RespContextError;
    }

    sideboardLocked = cmd.locked();
    if (sideboardLocked) {
        deck->setCurrentSideboardPlan(QList<MoveCard_ToZone>());
    }

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_sideboard_locked(sideboardLocked);
    ges.enqueueGameEvent(event, playerId);
    ges.setGameEventContext(Context_SetSideboardLock());

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdShuffle(const Command_Shuffle &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }

    if (conceded) {
        return Response::RespContextError;
    }

    if (cmd.has_zone_name() && cmd.zone_name() != ZoneNames::DECK) {
        return Response::RespFunctionNotAllowed;
    }

    Server_CardZone *zone = zones.value(ZoneNames::DECK);
    if (!zone) {
        return Response::RespNameNotFound;
    }

    zone->shuffle(cmd.start(), cmd.end());
    game->notePlayerEvent(rules::TriggerSpec::Event::Shuffled, playerId); // Mode$ Shuffled

    Event_Shuffle event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_start(cmd.start());
    event.set_end(cmd.end());
    ges.enqueueGameEvent(event, playerId);
    revealTopCardIfNeeded(zone, ges);

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdKeepHand(const Command_KeepHand & /*cmd*/, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    if (!game->keepOpeningHand(playerId, ges) && !game->isPregameComplete()) {
        return Response::RespFunctionNotAllowed;
    }
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdMulligan(const Command_Mulligan &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    if (!game->canMulligan(playerId)) {
        return Response::RespFunctionNotAllowed; // this player already kept
    }
    if (cmd.number() > static_cast<quint32>(std::numeric_limits<int>::max())) {
        return Response::RespContextError; // it would turn negative
    }

    game->suspendOpeningHandQuestionForMulligan(playerId, ges);

    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    Server_CardZone *_deck = zones.value(ZoneNames::DECK);
    int number = cmd.number();

    if (!hand->getCards().isEmpty()) {
        auto cardsToMove = QList<const CardToMove *>();
        for (auto &card : hand->getCards()) {
            auto *cardToMove = new CardToMove;
            cardToMove->set_card_id(card->getId());
            cardsToMove.append(cardToMove);
        }
        mutators::moveCard(this, ges, hand, cardsToMove, _deck, -1, 0, false);
        qDeleteAll(cardsToMove);
    }

    _deck->shuffle();
    ges.enqueueGameEvent(Event_Shuffle(), playerId);

    // The mulligan draw stays out of drawCardsWithUndo on purpose: a mulligan is not a game draw (no Drawn events,
    // no draw undo step), so it keeps the raw draw.
    drawCards(ges, number, false);

    Context_Mulligan context;
    context.set_number(static_cast<google::protobuf::uint32>(hand->getCards().size()));
    ges.setGameEventContext(context);

    game->refreshOpeningHandQuestionAfterMulligan(playerId, ges);
    return Response::RespOk;
}

QString Server_Player::miracleKeywordInHand(const Server_Card *card, bool &unsure) const
{
    unsure = false;
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library || !card) {
        return {};
    }
    const serverrules::BoardEvalScope evalScope(game, *library); // #3911: only reads, so the board is worked out once
    // A split card in hand has no single face (CR 709.4), but a static can still give it miracle.
    const rules::CardFace *face = serverrules::faceOf(*library, card);
    for (const QString &line : face ? face->keywords : QStringList()) {
        if (rules::AltCastSpec::parse(line).kind == rules::AltCastSpec::Miracle) {
            if (rules::AltCastSpec::parse(line).isSupported()) {
                return line;
            }
            unsure = true; // a printed miracle cost the server can't read
        }
    }
    // ZONE-KEYWORDS: a Miracle a static on the battlefield gives this card in hand (Lorehold-style grants).
    const GrantedKeywords granted = grantedHandKeywordsOf(game, *library, card);
    for (const QString &line : granted.keywords) {
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(line);
        if (spec.kind == rules::AltCastSpec::Miracle) {
            if (spec.isSupported()) {
                return line;
            }
            unsure = true; // a granted miracle cost the server can't read (Aminatou, Veil Piercer)
        }
    }
    // Only an undecided miracle counts: the grant of another keyword says nothing about this one.
    for (const QString &line : granted.uncertainKeywords) {
        unsure = unsure || rules::AltCastSpec::parse(line).kind == rules::AltCastSpec::Miracle;
    }
    return {};
}

void Server_Player::noteDrawEvents(int drawn, GameEventStorage *miracleGes)
{
    // Automated card effects: each card drawn may set off "whenever you draw a card". The card is not named.
    // Each event carries which card of the turn it was (`Number$ 2`: the second card drawn this turn), counted from the
    // per-player draw count the turn history keeps; the history is off (and the triggers too) with automation.
    const auto history = game->getTurnHistory();
    const int drawnThisTurn = history ? history->drawn.value(playerId, 0) : 0;
    // FirstCardInDrawStep$: the ordinal within the draw step, from the count snapshotted as it began.
    const bool inDrawStep =
        history && game->turn().getActivePhase() == 2 && history->drawnAtDrawStepStart.contains(playerId);
    const int stepStart = inDrawStep ? history->drawnAtDrawStepStart.value(playerId) : 0;
    for (int i = 0; i < drawn && i < 25; ++i) {
        const int ordinal = drawnThisTurn - drawn + i + 1;
        const int firstInStep = inDrawStep ? (ordinal == stepStart + 1 ? 1 : 0) : -1;
        game->notePlayerEvent(rules::TriggerSpec::Event::Drawn, playerId, ordinal, firstInStep);
    }
    // The cards drawn are one batch from the library to the hand; hidden, so only who drew is known.
    if (drawn > 0 && game->getAutomateCardEffects()) {
        TriggerEvent batch;
        batch.kind = rules::TriggerSpec::Event::ChangesZoneAll;
        batch.originZone = ZoneNames::DECK;
        batch.destinationZone = ZoneNames::HAND;
        batch.turnPlayerId = game->turn().getActivePlayer();
        ZoneBatchCard hidden;
        hidden.faceDown = true;
        hidden.nameless = true;
        hidden.ownerId = playerId;
        hidden.controllerId = playerId;
        for (int i = 0; i < drawn; ++i) {
            batch.batch.append(hidden);
        }
        game->noteZoneBatch(batch);
    }
    // KW-MIRACLE (CR 702.94a): the first card drawn this turn, if it has miracle, may be revealed and cast for its
    // miracle cost. The batch holds it when the turn's count was 0 before it; it is the oldest card of the batch.
    if (drawn <= 0 || !history || drawnThisTurn != drawn || lastDrawList.size() < drawn) {
        return;
    }
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    Server_Card *first = hand ? hand->getCard(lastDrawList.at(lastDrawList.size() - drawn)) : nullptr;
    bool unsure = false;
    const QString keyword = first ? miracleKeywordInHand(first, unsure) : QString();
    if (keyword.isEmpty() && !unsure) {
        return;
    }
    if (keyword.isEmpty()) {
        gaplog::noteResolveGap(game, QStringLiteral("manual:miracle"), first->getName(), QStringLiteral("miracle"), {},
                               QStringLiteral("a miracle the server can't read or decide: cast it by hand"),
                               QStringLiteral("noteDrawEvents"));
        if (miracleGes) {
            tellUnsureMiracle(first, *miracleGes);
        } else {
            deferMiracle(first, keyword);
        }
    } else if (!miracleGes || !openMiraclePrompt(first, keyword, *miracleGes)) {
        // A draw during a resolve (or another question) can't interrupt it: the offer waits for it to finish.
        deferMiracle(first, keyword);
    }
}

void Server_Player::tellUnsureMiracle(const Server_Card *card, GameEventStorage &ges) const
{
    const Event_GameLogNotice notice = gaplog::resolveRefusedNotice(
        -1, effecthandlers::nameOf(card), {},
        QStringLiteral("it may have miracle, but the server can't tell or can't work out the cost; if it does, you may "
                       "cast it by hand for its miracle cost now"),
        true);
    // The drawn card is hidden: the others get nothing, and an aside doesn't change how their own events are split.
    ges.enqueuePrivateAside(notice, playerId, playerId);
}

void Server_Player::deferMiracle(Server_Card *card, const QString &keyword)
{
    if (card) {
        deferredMiracles.append({card->getId(), keyword});
    }
}

void Server_Player::openDeferredMiraclePrompt(GameEventStorage &ges)
{
    if (conceded || game->getPendingResolve() || deferredMiracles.isEmpty()) {
        return;
    }
    const DeferredMiracle next = deferredMiracles.takeFirst();
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    Server_Card *card = hand ? hand->getCard(next.cardId) : nullptr;
    if (!card) {
        openDeferredMiraclePrompt(ges); // it left the hand meanwhile (discarded, played): the next one
        return;
    }
    if (next.keyword.isEmpty()) {
        tellUnsureMiracle(card, ges);
        openDeferredMiraclePrompt(ges); // a notice asks nothing: the next one
        return;
    }
    openMiraclePrompt(card, next.keyword, ges);
}

namespace
{
/// The faces a card in hand can be cast as: either half of a split card (an Aftermath half is cast only from the
/// graveyard, CR 702.127a), the faces of a modal card that aren't lands (a land is played, never cast), else the front
/// face. Empty for a card with one face, which needs none named.
QStringList castableFacesFromHand(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const auto lookup = library.find(card->getName());
    if (!lookup || lookup.script->faces.size() < 2) {
        return {};
    }
    const bool split = lookup.script->isSplit();
    if (!split && lookup.script->alternateMode != QLatin1String("Modal")) {
        return {lookup.script->faces.at(qMax(0, lookup.face)).name};
    }
    QStringList names;
    for (const rules::CardFace &face : lookup.script->faces) {
        const bool castable = split ? rules::AltCastSpec::firstSupported(face, rules::AltCastSpec::Aftermath).kind ==
                                          rules::AltCastSpec::None
                                    : !face.types.split(QLatin1Char(' ')).contains(QLatin1String("Land"));
        if (castable) {
            names.append(face.name);
        }
    }
    // KW-FUSE: a split card with Fuse is also cast as the whole card, both halves together.
    if (split && rules::fusedFaceOf(*lookup.script)) {
        names.append(lookup.script->cockatriceName());
    }
    return names;
}

const QString kPayAsFace = QStringLiteral("pay:"); ///< miracle option key: cast it as the face named after it
} // namespace

bool Server_Player::openMiraclePrompt(Server_Card *card, const QString &keyword, GameEventStorage &ges)
{
    if (conceded || game->getPendingResolve()) {
        return false;
    }
    const rules::AltCastSpec miracle = rules::AltCastSpec::parse(keyword);
    QStringList shards;
    for (const rules::ManaShard &shard : miracle.cost.mana.shards) {
        shards << shard.text;
    }
    for (const rules::CostPart &part : miracle.cost.parts) {
        shards << part.raw;
    }
    const QString cost = shards.isEmpty() ? QStringLiteral("0") : shards.join(QLatin1Char(' '));
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = playerId;
    pending.responderId = playerId;
    pending.cardId = card->getId();
    pending.cardName = card->getName();
    pending.miracle = true;
    pending.miracleKeyword = keyword;
    pending.spec.kind = PromptSpec::UnlessPay;
    pending.spec.responderId = playerId;
    pending.spec.min = 1;
    pending.spec.max = 1;
    // A card in hand is hidden: the others are told neither which card was drawn nor its cost (the options name it).
    pending.spec.hidesSource = true;
    pending.spec.text = QStringLiteral("Reveal the card you drew and cast it for its miracle cost?");
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    const QStringList faces = library ? castableFacesFromHand(*library, card) : QStringList();
    if (faces.size() > 1) {
        // The caster picks the half; "pay or decline" has room for one way to pay only.
        pending.spec.kind = PromptSpec::PickMode;
        for (const QString &face : faces) {
            pending.spec.options.append({kPayAsFace + face, QStringLiteral("Cast %1 for %2").arg(face, cost)});
        }
    } else {
        pending.spec.options.append({QStringLiteral("pay"), QStringLiteral("Cast it for %1").arg(cost)});
    }
    pending.spec.options.append({QStringLiteral("decline"), QStringLiteral("Keep it in hand")});
    pending.deadline = game->promptDeadline();
    game->openPrompt(pending, ges);
    return true;
}

Response::ResponseCode
Server_Player::answerMiracle(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_Card *card = hand ? hand->getCard(pending.cardId) : nullptr;
    if (!card || conceded || !stack) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card is no longer in hand"), ges);
        return Response::RespContextError;
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    const QString key = keys.value(0);
    if (key != QLatin1String("pay") && !key.startsWith(kPayAsFace)) {
        return Response::RespOk; // it stays in hand
    }
    // The spell names the face it is cast as, like any cast from hand. Without it a client only sees the whole card
    // ("Sorcery // Land") and may play a modal card as its land.
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    const QString face = key.startsWith(kPayAsFace) ? key.mid(kPayAsFace.size())
                         : library                  ? castableFacesFromHand(*library, card).value(0)
                                                    : QString();
    // Cast it: the move onto the stack is the cast (castFromZone is the hand); the caster then pays with
    // Command_PayCost, which prices the spell at its miracle cost (miracleKeywordOf).
    const QList<Server_Card *> before = stack->getCards();
    CardToMove move;
    move.set_card_id(pending.cardId);
    if (!face.isEmpty()) {
        move.set_active_face(face.toStdString());
    }
    if (mutators::moveCard(this, ges, hand, {&move}, stack, 0, 0) != Response::RespOk) {
        return Response::RespContextError;
    }
    Server_Card *spell = nullptr;
    for (Server_Card *candidate : stack->getCards()) {
        if (!before.contains(candidate)) {
            spell = candidate;
        }
    }
    // Forget casts whose spell has since left the stack, then note this one.
    miracleCasts.removeIf([stack](const MiracleCast &cast) {
        const auto &onStack = stack->getCards();
        return std::none_of(onStack.cbegin(), onStack.cend(), [&cast](const Server_Card *card) {
            return card->getSerial() == cast.spellSerial && card->getZoneChanges() == cast.zoneChanges;
        });
    });
    if (spell) {
        miracleCasts.append({spell->getSerial(), spell->getZoneChanges(), pending.miracleKeyword});
    }
    return Response::RespOk;
}

QString Server_Player::miracleKeywordOf(const Server_Card *spell) const
{
    const Server_CardZone *stack = zones.value(ZoneNames::STACK);
    if (!spell || !stack || spell->getZone() != stack) {
        return {};
    }
    for (const MiracleCast &cast : miracleCasts) {
        if (cast.spellSerial == spell->getSerial() && cast.zoneChanges == spell->getZoneChanges()) {
            return cast.keyword;
        }
    }
    return {};
}

Response::ResponseCode
Server_Player::cmdDrawCards(const Command_DrawCards &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    if (cmd.number() > static_cast<quint32>(std::numeric_limits<int>::max())) {
        return Response::RespContextError; // it would turn negative
    }

    drawCardsWithUndo(ges, static_cast<int>(cmd.number()), nullptr, &ges);
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdUndoDraw(const Command_UndoDraw & /*cmd*/, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    if (lastDrawList.isEmpty()) {
        Event_GameLogNotice event;
        event.set_notice_type(Event_GameLogNotice::UNDO_DRAW_FAILED);
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    }

    const int cardId = lastDrawList.takeLast();
    Response::ResponseCode retVal;
    auto *cardToMove = new CardToMove;
    cardToMove->set_card_id(cardId);
    if (const Server_Card *undrawn = zones.value(ZoneNames::HAND)->getCard(cardToMove->card_id())) {
        game->noteCardDrawn(undrawn, true);
    }
    retVal = mutators::moveCard(this, ges, zones.value(ZoneNames::HAND), QList<const CardToMove *>() << cardToMove,
                                zones.value(ZoneNames::DECK), 0, 0, false, true);
    delete cardToMove;
    if (retVal == Response::RespOk) {
        game->noteDrawUndone(playerId);
        game->noteCardsDrawn(playerId, 1, true);
        // The trigger the draw offered goes with the undone draw (CR 603.2).
        effectsupport::withdrawOffers(game, takeDrawOffers(cardId), ges);
    }

    return retVal;
}

Response::ResponseCode
Server_Player::cmdIncCounter(const Command_IncCounter &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    const int counterId = cmd.counter_id();
    Server_Counter *c = counters.value(counterId, nullptr);
    if (!c) {
        return Response::RespNameNotFound;
    }

    const int oldValue = c->getCount();
    bool didChange = c->incrementCount(cmd.delta());
    if (didChange && c->getId() == LIFE_COUNTER_ID) {
        if (c->getCount() > oldValue) {
            game->notePlayerEvent(rules::TriggerSpec::Event::LifeGained, playerId,
                                  c->getCount() - oldValue); // one gain, however large
        } else if (c->getCount() < oldValue) {
            noteLifeLost(oldValue - c->getCount(), ges); // one loss, however large
        }
    }
    if (didChange) {
        Event_SetCounter event;
        event.set_counter_id(c->getId());
        event.set_value(c->getCount());
        ges.enqueueGameEvent(event, playerId);
        onCounterChanged(c->getId(), oldValue, c->getCount(), ges);
    }

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdCreateCounter(const Command_CreateCounter &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    if (counters.size() >= MaxCounters) {
        return Response::RespContextError; // #4682
    }

    auto *c = new Server_Counter(newCounterId(), nameFromStdString(cmd.counter_name()), cmd.counter_color(),
                                 cmd.radius(), cmd.value());
    addCounter(c);

    Event_CreateCounter event;
    ServerInfo_Counter *counterInfo = event.mutable_counter_info();
    counterInfo->set_id(c->getId());
    counterInfo->set_name(c->getName().toStdString());
    counterInfo->mutable_counter_color()->CopyFrom(cmd.counter_color());
    counterInfo->set_radius(c->getRadius());
    counterInfo->set_count(c->getCount());
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdSetCounter(const Command_SetCounter &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    const int counterId = cmd.counter_id();
    Server_Counter *c = counters.value(counterId, nullptr);
    if (!c) {
        return Response::RespNameNotFound;
    }

    const int oldValue = c->getCount();
    bool didChange = c->setCount(cmd.value());
    if (didChange && c->getId() == LIFE_COUNTER_ID) {
        if (c->getCount() > oldValue) {
            game->notePlayerEvent(rules::TriggerSpec::Event::LifeGained, playerId,
                                  c->getCount() - oldValue); // one gain, however large
        } else if (c->getCount() < oldValue) {
            noteLifeLost(oldValue - c->getCount(), ges); // one loss, however large
        }
    }
    if (didChange) {
        Event_SetCounter event;
        event.set_counter_id(c->getId());
        event.set_value(c->getCount());
        ges.enqueueGameEvent(event, playerId);
        onCounterChanged(c->getId(), oldValue, c->getCount(), ges);
    }

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdDelCounter(const Command_DelCounter &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    const int counterId = cmd.counter_id();
    Server_Counter *counter = counters.value(counterId, nullptr);
    if (!counter) {
        return Response::RespNameNotFound;
    }
    if (counterId == LIFE_COUNTER_ID) {
        return Response::RespContextError; // CR 704.5a: without it the player never loses for life
    }
    counters.remove(counterId);
    delete counter;
    syncRestrictedMana(); // F4-S3: a deleted pool counter holds no mana, so its lots go
    syncPersistentMana();
    // Counter ids get reused, so forget commander links to a deleted counter.
    for (auto *links : {&commanderTaxCounters, &commanderDamageCounters}) {
        for (auto it = links->begin(); it != links->end();) {
            it = it.value() == counterId ? links->erase(it) : std::next(it);
        }
    }
    for (auto it = detachedCommanderDamage.begin(); it != detachedCommanderDamage.end();) {
        it = it.value() == counterId ? detachedCommanderDamage.erase(it) : std::next(it);
    }
    if (poisonCounterId == counterId) {
        poisonCounterId = -1;
    }
    if (speedCounterId == counterId) {
        speedCounterId = -1;
    }

    Event_DelCounter event;
    event.set_counter_id(counterId);
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdNextTurn(const Command_NextTurn &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }

    if (conceded && !isJudge()) {
        return Response::RespContextError;
    }

    // CR 102.1, CR 500.2: only the active player moves their turn on; a judge may pass it for anyone (#4662).
    // A player who drops keeps their seat with no client, so another seated player may pass a turn nobody is
    // connected to play. A test player's turn is played by its controller's client.
    if (!isJudge() && ges.getForcedByJudge() == -1 && game->turn().getActivePlayer() != playerId) {
        const auto &participants = game->getParticipants();
        const Server_AbstractParticipant *activeSeat = participants.value(game->turn().getActivePlayer());
        if (activeSeat != nullptr && activeSeat->isTestPlayer()) {
            activeSeat = participants.value(activeSeat->getTestPlayerControllerId());
        }
        if (activeSeat != nullptr && activeSeat->getUserInterface() != nullptr) {
            return Response::RespContextError;
        }
    }

    if (game->refusePass(this, ges)) {
        return Response::RespContextError;
    }

    // ATTACK-REQ (#4306): passing the turn before the declare attackers step gives up the required attacks.
    const rules::CardScriptLibrary *library = game->getRoom() && game->getRoom()->getServer()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    if (!isJudge() && !cmd.force() && library) {
        const QString reason =
            combat::attackRequirementWarning(game, *library, game->turn().getActivePhase(), -1, true);
        if (!reason.isEmpty()) {
            // Clients that don't know the force flag still get through: warn once, let the same command through
            // the second time.
            const QString token = QStringLiteral("%1:%2:turn:%3")
                                      .arg(game->turn().getTurnNumber())
                                      .arg(game->turn().getActivePhase())
                                      .arg(reason);
            const QByteArray prop = QStringLiteral("attackRequirementBlocked_%1").arg(playerId).toUtf8();
            if (game->property(prop.constData()).toString() == token) {
                game->setProperty(prop.constData(), QString());
            } else {
                game->setProperty(prop.constData(), token);
                Event_GameLogNotice event;
                event.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
                event.set_reason(reason.toStdString());
                ges.enqueueGameEvent(event, playerId);
                return Response::RespContextError;
            }
        }
    }

    // a judge's pass, their own or made for this player, is not held by an oversized hand or a trigger
    game->passTurn(isJudge() || ges.getForcedByJudge() != -1);
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdSetActivePhase(const Command_SetActivePhase &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }

    if (!isJudge()) {
        if (conceded) {
            return Response::RespContextError;
        }

        if (game->turn().getActivePlayer() != playerId) {
            return Response::RespContextError;
        }
    }

    // Cockatrice phases run from untap (0) to end step (10); anything else would index past the phase tables.
    if (cmd.phase() > 10) {
        return Response::RespInvalidData;
    }

    if (game->refusePass(this, ges)) {
        return Response::RespContextError;
    }

    // ATTACK-REQ (#4306): leaving combat or skipping the declare attackers step gives up the required attacks.
    const rules::CardScriptLibrary *library = game->getRoom() && game->getRoom()->getServer()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    if (!isJudge() && !cmd.force() && library) {
        const QString reason =
            combat::attackRequirementWarning(game, *library, game->turn().getActivePhase(), int(cmd.phase()), false);
        if (!reason.isEmpty()) {
            // Warn once, then let a second identical command through (old clients don't send force).
            const QString token = QStringLiteral("%1:%2:%3:%4")
                                      .arg(game->turn().getTurnNumber())
                                      .arg(game->turn().getActivePhase())
                                      .arg(int(cmd.phase()))
                                      .arg(reason);
            const QByteArray prop = QStringLiteral("attackRequirementBlocked_%1").arg(playerId).toUtf8();
            if (game->property(prop.constData()).toString() == token) {
                game->setProperty(prop.constData(), QString());
            } else {
                game->setProperty(prop.constData(), token);
                Event_GameLogNotice event;
                event.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
                event.set_reason(reason.toStdString());
                ges.enqueueGameEvent(event, playerId);
                return Response::RespContextError;
            }
        }
    }

    game->turn().setActivePhase(cmd.phase());

    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdSetDesignation(const Command_SetDesignation &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (cmd.designation() == Command_SetDesignation::CITYS_BLESSING) {
        if (!game->getCommanderRules() && !game->getAutomateCardEffects()) {
            return Response::RespFunctionNotAllowed;
        }
    } else if (!game->getCommanderRules()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded && !isJudge()) {
        return Response::RespContextError;
    }
    if (!Command_SetDesignation::Designation_IsValid(cmd.designation())) {
        return Response::RespContextError;
    }
    const int target = cmd.player_id();
    if (target != -1) {
        Server_AbstractPlayer *targetPlayer = game->getPlayers().value(target, nullptr);
        if (!targetPlayer || targetPlayer->getConceded()) {
            return Response::RespNameNotFound;
        }
    }
    // CR 724, CR 725: outside a judge, only the active player or the holder moves the monarch or the initiative,
    // except that a player takes it for themselves while something they control is resolving. Combat damage to the
    // holder needs no case of its own: only the active player's creatures attack (CR 508.1).
    // CR 702.131: the city's blessing is a player's own.
    if (!isJudge() && ges.getForcedByJudge() == -1) {
        // With automation off the top of the stack, or the waiting prompt, is what is resolving.
        const PendingResolve *pending = game->getPendingResolve();
        const bool resolving =
            !game->getAutomateCardEffects() &&
            ((!game->stack().getStackOrder().isEmpty() && game->stack().getStackOrder().last().playerId == playerId) ||
             (pending && pending->casterId == playerId));
        const bool allowed = cmd.designation() == Command_SetDesignation::CITYS_BLESSING
                                 ? target == playerId
                                 : game->turn().getActivePlayer() == playerId ||
                                       game->getDesignationHolder(cmd.designation()) == playerId ||
                                       (target == playerId && resolving);
        if (!allowed) {
            return Response::RespContextError;
        }
    }
    if (cmd.designation() == Command_SetDesignation::CITYS_BLESSING) {
        if (target == -1) {
            game->clearAllCitysBlessing(ges);
        } else {
            game->setCitysBlessing(target, !cmd.clear(), ges);
        }
        return Response::RespOk;
    }
    const int previous = game->getDesignationHolder(cmd.designation());
    game->setDesignationHolder(cmd.designation(), target, ges);
    if (cmd.designation() == Command_SetDesignation::MONARCH && target >= 0 && target != previous) {
        // P5d: Mode$ BecomeMonarch triggers see the new monarch.
        game->notePlayerEvent(rules::TriggerSpec::Event::BecomeMonarch, target);
    }
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdCommanderParty(const Command_CommanderParty &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded && !isJudge()) {
        return Response::RespContextError;
    }
    Server_CommanderParty &party = game->getCommanderParty();
    if (!party.active()) {
        return Response::RespFunctionNotAllowed;
    }

    bool changed = false;
    switch (cmd.action()) {
        case Command_CommanderParty::CHOOSE_CARD:
            changed = party.chooseCard(this, QString::fromStdString(cmd.card_id()), ges);
            break;
        case Command_CommanderParty::SET_POSITION:
            if (cmd.player_id() != -1 && cmd.player_id() != playerId && !isJudge()) {
                return Response::RespFunctionNotAllowed;
            }
            changed = party.setPosition(cmd.amount(), cmd.player_id(), ges);
            break;
        case Command_CommanderParty::ADVANCE_POSITION:
            if (cmd.player_id() != -1 && cmd.player_id() != playerId && !isJudge()) {
                return Response::RespFunctionNotAllowed;
            }
            changed = party.advancePosition(cmd.amount(), cmd.player_id(), ges);
            break;
        case Command_CommanderParty::SET_COUNTER:
            changed = party.changeCounter(QString::fromStdString(cmd.counter_key()), cmd.amount(), ges);
            break;
        case Command_CommanderParty::SET_PLAYER_COUNTER: {
            const int target = cmd.player_id();
            if (target != playerId && !isJudge()) {
                return Response::RespFunctionNotAllowed;
            }
            changed = party.changePlayerCounter(target, QString::fromStdString(cmd.counter_key()), cmd.amount(), ges);
            break;
        }
        case Command_CommanderParty::SET_STATUS: {
            const int target = cmd.player_id();
            if (target != playerId && !isJudge()) {
                return Response::RespFunctionNotAllowed;
            }
            changed = party.setStatus(target, QString::fromStdString(cmd.status_id()), ges);
            break;
        }
        case Command_CommanderParty::MOVE_COUNTERS: {
            const int target = cmd.player_id();
            if (target != playerId && !isJudge()) {
                return Response::RespFunctionNotAllowed;
            }
            changed = party.moveCounters(QString::fromStdString(cmd.counter_key()),
                                         QString::fromStdString(cmd.target_counter_key()), target, cmd.amount(), ges);
            break;
        }
        default:
            return Response::RespContextError;
    }
    if (!changed) {
        return Response::RespContextError;
    }
    // The party state travels in the game state event, so every client refreshes from one place.
    game->sendGameStateToPlayers();
    return Response::RespOk;
}

bool Server_Player::hasLifeCounter() const
{
    for (const Server_Counter *c : counters) {
        if (c->getName() == QLatin1String("life")) {
            return true;
        }
    }
    return false;
}

void Server_Player::forgetDrawnCard(int cardId)
{
    lastDrawList.removeAll(cardId);
    drawOffers.remove(cardId);
}

const QList<int> &Server_Player::getLastDrawList() const
{
    return lastDrawList;
}

void Server_Player::rememberDrawOffers(int cardId, const QList<QPair<int, int>> &offers)
{
    drawOffers.insert(cardId, offers);
}

QList<QPair<int, int>> Server_Player::takeDrawOffers(int cardId)
{
    return drawOffers.take(cardId);
}

void Server_Player::clearDrawOffers()
{
    drawOffers.clear();
}

int Server_Player::getSpeed() const
{
    const Server_Counter *c = counters.value(speedCounterId, nullptr);
    return c ? qBound(0, c->getCount(), MAX_SPEED) : 0;
}

void Server_Player::setSpeed(int value, GameEventStorage &ges)
{
    value = qBound(0, value, MAX_SPEED);
    Server_Counter *c = counters.value(speedCounterId, nullptr);
    if (!c) {
        if (value == 0) {
            return;
        }
        c = createCounter(QStringLiteral("speed"), makeColor(255, 120, 60), 0, &ges);
        speedCounterId = c->getId();
    }
    if (c->getCount() != value) {
        setCounterValue(c, value, ges);
    }
}

void Server_Player::startYourEngines(GameEventStorage &ges)
{
    if (game->getAutomateCardEffects() && getSpeed() == 0) {
        setSpeed(1, ges);
    }
}

void Server_Player::noteLifeLost(int amount, GameEventStorage &ges)
{
    game->notePlayerEvent(rules::TriggerSpec::Event::LifeLost, playerId, amount);
    // CR 702.179: speed increases once on each of its owner's turns when an opponent loses life.
    if (amount <= 0 || !game->getAutomateCardEffects()) {
        return;
    }
    auto *turnPlayer = qobject_cast<Server_Player *>(game->getPlayers().value(game->turn().getActivePlayer(), nullptr));
    if (!turnPlayer || turnPlayer == this || turnPlayer->getConceded() ||
        (turnPlayer->speedRaisedTurn == game->turn().getTurnNumber() &&
         turnPlayer->getSpeed() >= turnPlayer->speedRaisedTo)) {
        return;
    }
    const int speed = turnPlayer->getSpeed();
    if (speed >= 1 && speed < MAX_SPEED) {
        turnPlayer->speedRaisedTurn = game->turn().getTurnNumber();
        turnPlayer->speedRaisedTo = speed + 1;
        turnPlayer->setSpeed(speed + 1, ges);
    }
}

int Server_Player::getLifeTotal() const
{
    for (const Server_Counter *c : counters) {
        if (c->getName() == QLatin1String("life")) {
            return c->getCount();
        }
    }
    return 0;
}

void Server_Player::changeLife(int delta, GameEventStorage &ges, bool recordGainHistory, bool undo, int *applied)
{
    if (applied) {
        *applied = 0;
    }
    for (Server_Counter *c : counters) {
        if (c->getName() != QLatin1String("life")) {
            continue;
        }
        const int oldValue = c->getCount();
        if (c->incrementCount(delta)) {
            const int appliedDelta = c->getCount() - oldValue;
            if (applied) {
                *applied = appliedDelta;
            }
            if (undo) {
                // a revert is neither a loss nor a gain: no event, no history
            } else if (c->getCount() < oldValue) {
                noteLifeLost(oldValue - c->getCount(), ges);
            } else if (recordGainHistory) {
                game->noteLifeGained(playerId,
                                     c->getCount() - oldValue); // history only: no gain trigger is offered from here
            }
            Event_SetCounter event;
            event.set_counter_id(c->getId());
            event.set_value(c->getCount());
            ges.enqueueGameEvent(event, playerId);
            onCounterChanged(c->getId(), oldValue, c->getCount(), ges);
        }
        return;
    }
}

bool Server_Player::changeCounter(int counterId, int delta, GameEventStorage &ges, bool mirrorLife)
{
    Server_Counter *c = counters.value(counterId, nullptr);
    if (!c) {
        return false;
    }
    const int oldValue = c->getCount();
    if (c->incrementCount(delta)) {
        Event_SetCounter event;
        event.set_counter_id(c->getId());
        event.set_value(c->getCount());
        ges.enqueueGameEvent(event, playerId);
        onCounterChanged(c->getId(), oldValue, c->getCount(), ges, mirrorLife);
    }
    return true;
}

Response::ResponseCode
Server_Player::cmdResolveCard(const Command_ResolveCard &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    const serverrules::ForgetOnCastSweep sweepSpentBindings(game); // CS6: a spell this resolve moved off the stack
    const int pressedBy = std::exchange(resolvePressedBy, -1);
    const GameEventStorage::ResolvedByScope resolvedBy(ges, playerId, pressedBy);
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_Card *card = stack ? stack->getCard(cmd.card_id()) : nullptr;
    if (!card) {
        return Response::RespNameNotFound;
    }

    if (cmd.has_expected_offer_count() && int(cmd.expected_offer_count()) != card->getOfferCount()) {
        return Response::RespContextError; // OPPONENT-RESOLVES: the sender's click came after somebody else's
    }

    if (cmd.merge()) {
        // #2018: merging resolves nothing, so it leaves an open question (and a paused resolve) as it is.
        return mergeOfferGroup(card, *library, ges);
    }
    ges.setResolvingCard(card->getId());
    if (game->spliceOfferFor(playerId, card->getId())) {
        // Told to the caster alone: the others must not learn that there is an offer.
        const Event_GameLogNotice event = gaplog::resolveRefusedNotice(
            -1, effecthandlers::nameOf(card), {}, QStringLiteral("answer the splice offer first"), true);
        ges.enqueuePrivateAside(event, playerId, playerId);
        return Response::RespContextError;
    }
    if (const PendingResolve *pending = game->getPendingResolve()) {
        if (pending->paused) {
            // F1-6: part of that spell has happened; nothing else resolves until its last pick is made or given up.
            gaplog::noteResolveGap(game, QStringLiteral("pick:resolve-busy"), card->getName(), {}, {}, {},
                                   QStringLiteral("resolve"));
            const Event_GameLogNotice event = gaplog::resolveRefusedNotice(
                -1, serverrules::publicIdentityOf(card).name, {},
                QStringLiteral("the spell that is resolving is waiting for an answer"), true);
            ges.enqueueGameEvent(event, playerId);
            return Response::RespContextError;
        }
        if (pending->crewNeeded >= 0) {
            // KW-CREW-COST: a Crew ability whose cost is not paid yet is not on the stack to resolve; answer or cancel
            // it.
            const Event_GameLogNotice event = gaplog::resolveRefusedNotice(
                -1, serverrules::publicIdentityOf(card).name, {},
                QStringLiteral("choose the crew for the Crew cost first (or cancel the activation)"), true);
            ges.enqueueGameEvent(event, playerId);
            return Response::RespContextError;
        }
        if (pending->casterId != playerId) {
            const Event_GameLogNotice event =
                gaplog::resolveRefusedNotice(-1, serverrules::publicIdentityOf(card).name, {},
                                             QStringLiteral("another spell is waiting for an answer"), true);
            gaplog::noteResolveGap(game, QStringLiteral("pick:resolve-busy"), card->getName(), {}, {}, {},
                                   QStringLiteral("resolve")); // GAP-LOG-2
            ges.enqueueGameEvent(event, playerId);
            return Response::RespContextError;
        }
        if (pending->castChoice != PendingResolve::NoCastChoice && pending->cardId == card->getId()) {
            // MODES-AT-CAST: the spell's modes are chosen as it is cast, before anything can resolve it.
            const Event_GameLogNotice event = gaplog::resolveRefusedNotice(
                -1, serverrules::publicIdentityOf(card).name, {},
                pending->castChoice == PendingResolve::CastExtraCost
                    ? QStringLiteral("choose the additional cost first")
                : pending->castChoice == PendingResolve::CastNumber ? QStringLiteral("announce the number first")
                                                                    : QStringLiteral("choose the spell's modes first"),
                true);
            ges.enqueueGameEvent(event, playerId);
            return Response::RespContextError;
        }
    }
    // CR 405.5, CR 608.1: the top object resolves first. A judge may resolve out of order; a resolve that is already
    // asking about this card carries on.
    const QList<StackRef> &order = game->stack().getStackOrder(); // bottom to top; a grouped offer is one entry
    const int position = order.indexOf(StackRef{playerId, card->getId()});
    const PendingResolve *asking = game->getPendingResolve();
    // CR 603.3b: a player orders their own triggers that are put on the stack together, and nothing here reorders the
    // stack, so one of them may resolve from under the others of its batch. A later one resolves first (CR 405.5).
    const auto onlyOwnBatchTriggersAbove = [&](int from) {
        for (int i = from; i < order.size(); ++i) {
            Server_AbstractPlayer *owner = game->getPlayers().value(order[i].playerId);
            Server_CardZone *theirStack = owner ? owner->getZones().value(ZoneNames::STACK) : nullptr;
            const Server_Card *entry = theirStack ? theirStack->getCard(order[i].cardId) : nullptr;
            if (order[i].playerId != playerId || order[i].batch != order[from].batch || !entry ||
                !entry->isOfferedTrigger() || entry->isOfferedAbility()) {
                return false;
            }
        }
        return true;
    };
    if (!isJudge() && ges.getForcedByJudge() == -1 && position >= 0 && position != order.size() - 1 &&
        !(asking && asking->cardId == card->getId()) && !onlyOwnBatchTriggersAbove(position)) {
        const Event_GameLogNotice event =
            gaplog::resolveRefusedNotice(-1, serverrules::publicIdentityOf(card).name, {},
                                         QStringLiteral("what is above it on the stack resolves first"), true);
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    }
    if (asking) {
        game->closePrompt(Event_PromptClosed::SUPERSEDED, QStringLiteral("replaced by a new resolve"), ges);
    }
    const QString faceName = nameFromStdString(cmd.face_name());
    const quint32 count = cmd.has_count() ? cmd.count() : 1;
    if (count == 1) {
        return advanceResolve(card, stack, {}, ges, faceName, pressedBy);
    }

    // G1b: resolve N (or every) member of a grouped trigger offer in this one command.
    if (!card->isOfferedTrigger()) {
        const QString reason = QStringLiteral("only a trigger offer resolves more than once in one command");
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve-count"), card->getName(), {}, {}, reason,
                               QStringLiteral("resolve"));
        const Event_GameLogNotice event =
            gaplog::resolveRefusedNotice(-1, serverrules::publicIdentityOf(card).name, {}, reason, true);
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    }
    const auto offerKeys = [this]() {
        QSet<QPair<int, int>> keys;
        for (Server_AbstractPlayer *other : game->getPlayers()) {
            Server_CardZone *theirStack = other->getZones().value(ZoneNames::STACK);
            for (Server_Card *c : theirStack ? theirStack->getCards() : QList<Server_Card *>()) {
                if (c->isOfferedTrigger() || c->isOfferedAbility()) {
                    keys.insert({other->getPlayerId(), c->getId()});
                }
            }
        }
        return keys;
    };
    const int tokenId = card->getId();
    const QString tokenName = card->getName();
    const QSet<QPair<int, int>> offersBefore = offerKeys();
    const int recordedBefore = game->getResolvesRecorded();
    int resolved = 0;
    QString stopReason;
    Response::ResponseCode first = Response::RespOk;
    while (Server_Card *token = stack->getCard(tokenId)) {
        if (count > 0 && quint32(resolved) >= count) {
            break;
        }
        const int pushedBefore = game->getResolvesRecorded();
        const Response::ResponseCode result = advanceResolve(token, stack, {}, ges, faceName, pressedBy);
        if (result != Response::RespOk) {
            stopReason = QStringLiteral("a member was refused");
            if (resolved == 0) {
                first = result;
            }
            break;
        }
        if (game->getResolvesRecorded() == pushedBefore) {
            stopReason = QStringLiteral("a member needs an answer");
            break;
        }
        ++resolved;
        if (game->getPendingResolve()) {
            stopReason = QStringLiteral("a question is waiting for an answer");
            break;
        }
        if (!game->enteredCards().isEmpty()) {
            // Cards that entered get their replacements and triggers when this command finishes, as after any resolve.
            stopReason = QStringLiteral("a resolved member put cards onto the battlefield");
            break;
        }
        if (game->hasPendingTriggerEvents()) {
            // What the member did may set off triggers; offer them now so the next member sees the stack as it is.
            QList<QPair<int, int>> made;
            game->offerTriggers(ges, &made);
            if (!made.isEmpty()) {
                game->addOffersToLastResolve(made);
                stopReason = QStringLiteral("a resolved member put a new offer on a stack");
                break;
            }
        }
        for (const QPair<int, int> &key : offerKeys()) {
            if (!offersBefore.contains(key) && !(key.first == playerId && key.second == tokenId)) {
                stopReason = QStringLiteral("a resolved member put a new offer on a stack");
                break;
            }
        }
        if (!stopReason.isEmpty()) {
            break;
        }
    }
    game->foldResolveRecords(game->getResolvesRecorded() - recordedBefore);
    const Server_Card *left = stack->getCard(tokenId);
    const int remaining = left ? left->getOfferCount() : 0;
    if (remaining > 0 && !stopReason.isEmpty()) {
        Event_GameLogNotice event;
        event.set_notice_type(Event_GameLogNotice::OFFER_GROUP_STOPPED);
        event.set_card_id(tokenId);
        event.set_card_name(tokenName.toStdString());
        event.set_value(resolved);
        event.set_remaining(remaining);
        event.set_reason(stopReason.toStdString());
        ges.enqueueGameEvent(event, playerId);
    }
    return resolved > 0 ? Response::RespOk : first;
}

Response::ResponseCode
Server_Player::mergeOfferGroup(Server_Card *card, const rules::CardScriptLibrary &library, GameEventStorage &ges)
{
    // #1748: a player asks for the repeated offers on their stack to become one group; nothing merges on its own.
    const auto refuse = [&](const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:merge"), card->getName(), {}, {}, reason,
                               QStringLiteral("resolve"));
        const Event_GameLogNotice event =
            gaplog::resolveRefusedNotice(-1, serverrules::publicIdentityOf(card).name, {}, reason, true);
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    };
    if (!card->isOfferedTrigger() || card->isOfferedAbility()) {
        return refuse(QStringLiteral("only a trigger offer merges with other offers"));
    }
    // #2018: an undo still in reach that resolved a member of an offer token (its spellCardId, or a folded member's)
    // would look for that token, so the token is never taken in by a merge, nor is it the survivor, until that undo is
    // out of reach. Offers a reachable resolve put on the stack may merge: undoing it withdraws them through the group
    // they are in now (withdrawOffers).
    const auto undoReaches = [this](const Server_Card *offer) {
        const std::function<bool(const ResolveRecord &)> names = [&](const ResolveRecord &record) {
            if ((record.casterPlayerId == playerId || record.stackOwnerPlayerId == playerId) &&
                record.spellCardId == offer->getId()) {
                return true;
            }
            for (const ResolveRecord &member : record.members) {
                if (names(member)) {
                    return true;
                }
            }
            return false;
        };
        for (int i = 0; i < game->resolveRecordCount(); ++i) {
            if (names(game->resolveRecordAt(i))) {
                return true;
            }
        }
        return false;
    };
    // #2018: a member paused on a question stays where it is; the merge is refused if it would be the survivor.
    const PendingResolve *pending = game->getPendingResolve();
    const auto isPending = [pending, this](const Server_Card *offer) {
        return pending && pending->casterId == playerId && pending->cardId == offer->getId();
    };
    if (isPending(card)) {
        return refuse(QStringLiteral("this offer is waiting on an answer; merge it once that is settled"));
    }
    if (undoReaches(card)) {
        return refuse(QStringLiteral("an undo can still reach this offer; merge it once that is settled"));
    }
    QString heldReason; // why a neighbouring offer of this group was held back, if one was
    const auto keepApart = [&](const Server_Card *offer) {
        if (isPending(offer)) {
            heldReason = QStringLiteral("the next offer of this trigger is waiting on an answer; merge once that is "
                                        "settled");
            return true;
        }
        if (undoReaches(offer)) {
            heldReason = QStringLiteral("an undo can still reach the next offer of this trigger; merge once that is "
                                        "settled");
            return true;
        }
        return false;
    };
    const QString name = card->getName();
    const int tokenId = card->getId();
    const int merged = effectsupport::mergeOffers(
        this, card, library, game->getRoom()->getServer()->getTriggerOfferMemberLimit(), ges, keepApart);
    if (merged == 0) {
        return refuse(heldReason.isEmpty()
                          ? QStringLiteral("there is no other offer of this trigger next to it on the stack to merge")
                          : heldReason);
    }
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::OFFERS_MERGED);
    event.set_card_id(tokenId);
    event.set_card_name(name.toStdString());
    event.set_value(merged);
    event.set_remaining(card->getOfferCount());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

bool Server_Player::chorusApplies(const Server_Card *spell) const
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library || spell->getFaceDown() || spell->isOfferedAbility() || spell->isOfferedTrigger()) {
        return false;
    }
    const serverrules::FaceChoice chosen = serverrules::chooseFace(*library, spell);
    if (!chosen) {
        return false;
    }
    const rules::CardFace &face = chosen.script->faces[chosen.face];
    if (spell->getAnnouncedCounts().size() > rules::announcedCosts(face).size()) {
        return true; // announced while Chorus was out; paying and resolving read that answer
    }
    if (!face.types.contains(QLatin1String("Creature"))) {
        return false;
    }
    // Only the caster's own Chorus lets them pay the extra cost (CR 109.5 "you"), never an opponent's.
    const Server_CardZone *table = getZones().value(ZoneNames::TABLE);
    for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
        if (card->getFaceDown() || !serverrules::exists(card)) {
            continue;
        }
        const rules::CardFace *held = serverrules::faceOf(*library, card);
        for (const QString &line : held ? held->keywords : QStringList()) {
            if (rules::isChorusKeyword(line)) {
                return true;
            }
        }
    }
    return false;
}

bool Server_Player::castNumberUnanswered(const Server_Card *spell) const
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library || spell->getFaceDown() || spell->isOfferedAbility() || spell->isOfferedTrigger()) {
        return false;
    }
    const serverrules::FaceChoice chosen = serverrules::chooseFace(*library, spell);
    if (!chosen) {
        return false;
    }
    const rules::CardFace &face = chosen.script->faces[chosen.face];
    return (rules::castNumberRange(face) && spell->getAnnouncedNumber() < 0) ||
           spell->getAnnouncedCounts().size() < rules::announcedCostsWith(face, chorusApplies(spell)).size();
}

bool Server_Player::openCastNumber(Server_Card *spell, GameEventStorage &ges)
{
    if (!castNumberUnanswered(spell)) {
        return false;
    }
    const serverrules::FaceChoice chosen =
        serverrules::chooseFace(*game->getRoom()->getServer()->getCardScriptLibrary(), spell);
    const rules::CardFace &face = chosen.script->faces[chosen.face];
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = playerId;
    pending.responderId = playerId;
    pending.cardId = spell->getId();
    pending.cardName = spell->getName();
    pending.spec.valid = true;
    const auto range = rules::castNumberRange(face);
    if (range && spell->getAnnouncedNumber() < 0) {
        pending.spec.kind = PromptSpec::PickMode;
        pending.spec.min = 1; // one of the listed numbers
        pending.spec.max = 1;
        pending.spec.text = QStringLiteral("Choose a number for %1").arg(spell->getName());
        for (int n = range->first; n <= range->second; ++n) {
            pending.spec.options.append({QString::number(n), QString::number(n)});
        }
    } else {
        // How often the next additional cost is paid: any number from 0.
        const QString cost =
            rules::announcedCostsWith(face, chorusApplies(spell)).at(spell->getAnnouncedCounts().size()).text;
        pending.spec.kind = PromptSpec::PickAmounts;
        pending.spec.min = 0;
        pending.spec.max = rules::kMaxAnnouncedPayments;
        pending.spec.text = QStringLiteral("How many times do you pay %1 for %2?").arg(cost, spell->getName());
        PromptOption option;
        option.key = QStringLiteral("number");
        option.label = QStringLiteral("Number");
        option.max = rules::kMaxAnnouncedPayments;
        pending.spec.options.append(option);
    }
    pending.deadline = game->promptDeadline();
    pending.castChoice = PendingResolve::CastNumber;
    game->openPrompt(pending, ges);
    return true;
}

void Server_Player::openCastChoice(Server_Card *spell, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    if (!library || !stack || conceded || !game->getAutomateCardEffects() || game->getPendingResolve() ||
        spell->getFaceDown() || spell->isOfferedAbility() || spell->isOfferedTrigger()) {
        return; // a question is already open, or nothing to ask: modes are asked when the spell resolves, as before
    }
    // 17b: `K:AlternateAdditionalCost` is a required additional cost with a choice. It is asked first: a Charm mode
    // cost may read it (CharmNum$), so the extra-cost question must close before the mode probe runs.
    if (spell->getExtraCostChoice() < 0) {
        const serverrules::FaceChoice chosen = serverrules::chooseFace(*library, spell);
        const rules::ExtraCostChoice extra =
            chosen ? rules::ExtraCostChoice::forFace(chosen.script->faces[chosen.face]) : rules::ExtraCostChoice();
        if (extra.isSupported()) {
            PendingResolve pending;
            pending.promptId = game->newPromptId();
            pending.casterId = playerId;
            pending.responderId = playerId;
            pending.cardId = spell->getId();
            pending.cardName = spell->getName();
            pending.spec.kind = PromptSpec::PickMode;
            pending.spec.valid = true;
            pending.spec.min = 1;
            pending.spec.max = 1;
            pending.spec.text = QStringLiteral("Choose the additional cost for %1").arg(spell->getName());
            for (int i = 0; i < extra.options.size(); ++i) {
                pending.spec.options.append({QString::number(i), extra.texts.value(i)});
            }
            pending.deadline = game->promptDeadline();
            pending.castChoice = PendingResolve::CastExtraCost;
            game->openPrompt(pending, ges);
            return;
        }
    }
    if (openCastNumber(spell, ges)) {
        return;
    }
    if (!spell->getCastModesChosen()) {
        ResolveRecord record;
        PromptCursor cursor;
        cursor.castProbe = true;
        const QString reason = CardEffectResolver(game, resolverControllerFor(game, spell, this), *library)
                                   .resolve(spell, stack, ges, &record, nullptr, &cursor);
        if (reason.isEmpty() && cursor.needed.valid && cursor.needed.charmMode) {
            PendingResolve pending;
            pending.promptId = game->newPromptId();
            pending.casterId = playerId;
            pending.responderId = playerId;
            pending.cardId = spell->getId();
            pending.cardName = spell->getName();
            pending.spec = cursor.needed;
            // 20: an Entwine spell may take every mode at once by paying its entwine cost. The option is offered
            // only when all modes are legal and the spell could not already choose them all; the answer records
            // the marker.
            const serverrules::FaceChoice faceChoice = serverrules::chooseFace(*library, spell);
            if (faceChoice) {
                const rules::CardFace &face = faceChoice.script->faces[faceChoice.face];
                const rules::ModeOrTargetCost entwine =
                    rules::ModeOrTargetCost::firstSupported(face, rules::ModeOrTargetCost::Entwine);
                if (entwine.kind != rules::ModeOrTargetCost::None) {
                    QStringList allModes;
                    for (const rules::ScriptAbility &ability : face.abilities) {
                        if (ability.kind == QLatin1String("SP") && ability.api == QLatin1String("Charm")) {
                            allModes =
                                rules::PlayerLinkSpec(ability).choices().split(QLatin1Char(','), Qt::SkipEmptyParts);
                            break;
                        }
                    }
                    bool everyModeLegal = !allModes.isEmpty();
                    for (const QString &mode : std::as_const(allModes)) {
                        bool offered = false;
                        for (const PromptOption &option : pending.spec.options) {
                            offered = offered || option.key == mode.trimmed();
                        }
                        everyModeLegal = everyModeLegal && offered;
                    }
                    if (everyModeLegal && pending.spec.max < pending.spec.options.size()) {
                        QStringList shards;
                        for (const rules::ManaShard &shard : entwine.cost.mana.shards) {
                            shards << shard.text;
                        }
                        for (const rules::CostPart &part : entwine.cost.parts) {
                            shards << part.raw;
                        }
                        PromptOption option;
                        option.key = rules::kEntwineModeKey;
                        option.label = QStringLiteral("All modes (entwine %1)")
                                           .arg(shards.isEmpty() ? QStringLiteral("0") : shards.join(QLatin1Char(' ')));
                        pending.spec.options.append(option);
                    }
                }
            }
            pending.deadline = game->promptDeadline();
            pending.castChoice = PendingResolve::CastModes;
            game->openPrompt(pending, ges);
            return;
        }
    }
    if (spell->getSpliceChosen() || game->spliceOfferFor(playerId, spell->getId())) {
        return;
    }
    // SPLICE (CR 702.47): as the spell is cast, its caster may reveal cards from their hand with a Splice line that
    // matches the spell's types and pay each one's cost; the spell gains their effects. The cards stay in hand. Only
    // the caster is asked and told: what they could splice is hidden, and so is that they could.
    const serverrules::FaceChoice spliceFace = serverrules::chooseFace(*library, spell);
    const rules::CardFacts spellFacts = serverrules::factsOf(*library, spell, true);
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    if (!spliceFace || !spellFacts.typesKnown || !hand) {
        return;
    }
    // A permanent spell with no spell effect is put onto the battlefield by Resolve: there is no chain to add a
    // spliced effect to, so it is not offered (a permanent with an effect resolves through the chain and is).
    bool hostHasEffect = false;
    for (const rules::ScriptAbility &ability : spliceFace.script->faces[spliceFace.face].abilities) {
        hostHasEffect = hostHasEffect || ability.kind == QLatin1String("SP");
    }
    if (!hostHasEffect) {
        return;
    }
    const QList<Server_Card *> handCards = hand->getCards();
    QList<Server_Card *> candidates;
    QMap<int, rules::Cost> costs; // card id -> the splice cost it would add
    for (Server_Card *card : handCards) {
        if (card == spell || card->getFaceDown()) {
            continue;
        }
        const serverrules::FaceChoice cardFace = serverrules::chooseFace(*library, card);
        if (!cardFace) {
            continue;
        }
        const rules::AltCastSpec spec =
            rules::AltCastSpec::firstSpliceFor(cardFace.script->faces[cardFace.face], spellFacts.types);
        if (spec.kind != rules::AltCastSpec::Splice) {
            continue;
        }
        candidates.append(card);
        costs.insert(card->getId(), spec.cost);
    }
    if (candidates.isEmpty()) {
        return;
    }
    const auto costText = [](const rules::Cost &cost) {
        QStringList words;
        for (const rules::ManaShard &shard : cost.mana.shards) {
            words << shard.text;
        }
        for (const rules::CostPart &part : cost.parts) {
            words << part.raw;
        }
        return words.isEmpty() ? QStringLiteral("0") : words.join(QLatin1Char(' '));
    };
    PendingResolve splicePending;
    splicePending.casterId = playerId;
    splicePending.responderId = playerId;
    splicePending.cardId = spell->getId();
    splicePending.cardName = spell->getName();
    splicePending.spec.kind = PromptSpec::PickCards;
    splicePending.spec.valid = true;
    splicePending.spec.min = 0; // any number, none included
    splicePending.spec.max = int(candidates.size());
    splicePending.spec.text = QStringLiteral("Splice cards onto %1?").arg(spell->getName());
    for (Server_Card *card : candidates) {
        PromptOption option;
        option.key = QStringLiteral("c%1").arg(card->getId());
        option.label = QStringLiteral("%1 (%2)").arg(card->getName(), costText(costs.value(card->getId())));
        option.playerId = playerId;
        option.zoneName = ZoneNames::HAND;
        option.cardId = card->getId();
        splicePending.spec.options.append(option);
    }
    splicePending.deadline = game->promptDeadline();
    game->openSpliceOffer(splicePending, ges);
}

Response::ResponseCode
Server_Player::answerSpliceOffer(const PendingResolve &offer, const QStringList &keys, GameEventStorage &ges)
{
    // SPLICE (CR 702.47a): the chosen cards are revealed and stay in hand; the spell records them so the payment
    // charges their costs and the resolve adds their effects. Choosing none tells the others nothing.
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    Server_Card *spell = stack ? stack->getCard(offer.cardId) : nullptr;
    if (!spell || !hand || conceded) {
        game->closeSpliceOffer(offer.promptId, Event_PromptClosed::STALE,
                               QStringLiteral("the spell is no longer on the stack"), ges);
        return Response::RespContextError;
    }
    QList<int> ids;
    QStringList names;
    for (const QString &key : keys) {
        for (const PromptOption &option : offer.spec.options) {
            if (option.key != key) {
                continue;
            }
            const Server_Card *card = hand->getCard(option.cardId);
            if (!card) {
                return Response::RespContextError; // keep the question open: the card is gone
            }
            ids.append(card->getId());
            names.append(card->getName());
        }
    }
    game->closeSpliceOffer(offer.promptId, Event_PromptClosed::ANSWERED, QString(), ges);
    spell->setSplicedCardIds(ids, names);
    if (ids.isEmpty()) {
        return Response::RespOk;
    }
    effectsupport::showHand(this, hand, ids, true, playerId, ges);
    static const QString splicePrefix = QStringLiteral("Spliced: ");
    QStringList lines;
    for (const QString &line : spell->getAnnotation().split(QLatin1Char('\n'))) {
        if (!line.isEmpty() && !line.startsWith(splicePrefix)) {
            lines.append(line);
        }
    }
    lines.append(splicePrefix + names.join(QStringLiteral(", ")));
    setCardAttrHelper(ges, playerId, ZoneNames::STACK, spell->getId(), AttrAnnotation, lines.join(QLatin1Char('\n')));
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::answerCastChoice(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_Card *spell = stack ? stack->getCard(pending.cardId) : nullptr;
    if (!spell || conceded) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the spell is no longer on the stack"), ges);
        return Response::RespContextError;
    }
    QStringList chosenKeys = keys;
    if (keys.contains(rules::kEntwineModeKey)) {
        // 20: the entwine option takes every mode. The marker stays last in the list: the resolver reads only the real
        // mode names, the payment reads the marker and charges the entwine cost.
        QStringList all;
        for (const PromptOption &option : pending.spec.options) {
            if (option.key != rules::kEntwineModeKey) {
                all.append(option.key);
            }
        }
        if (!all.isEmpty()) {
            all.append(rules::kEntwineModeKey);
            chosenKeys = all;
        }
    }
    QStringList texts;
    for (const QString &key : chosenKeys) { // in the order picked, so a repeated mode is listed each time
        for (const PromptOption &option : pending.spec.options) {
            if (option.key == key) {
                texts.append(option.label);
            }
        }
    }
    if (pending.castChoice == PendingResolve::CastNumber) {
        // The answer was checked against the question's options and limits, which are all numbers.
        bool ok = false;
        const int value = keys.size() == 1 ? keys.first().toInt(&ok) : -1;
        if (!ok || value < 0) {
            return Response::RespContextError; // keep the question open
        }
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        const serverrules::FaceChoice chosenFace =
            serverrules::chooseFace(*game->getRoom()->getServer()->getCardScriptLibrary(), spell);
        const rules::CardFace *face = chosenFace ? &chosenFace.script->faces[chosenFace.face] : nullptr;
        QString announced = QStringLiteral("Announced: %1").arg(value);
        if (face && rules::castNumberRange(*face) && spell->getAnnouncedNumber() < 0) {
            spell->setAnnouncedNumber(value);
        } else {
            QList<int> counts = spell->getAnnouncedCounts();
            const QList<rules::AnnouncedCost> costs =
                face ? rules::announcedCostsWith(*face, chorusApplies(spell)) : QList<rules::AnnouncedCost>();
            if (counts.size() < costs.size()) { // name the cost, so several counts can be told apart
                announced = QStringLiteral("Announced (%1): %2").arg(costs.at(counts.size()).text).arg(value);
            }
            counts.append(value);
            spell->setAnnouncedCounts(counts);
        }
        QStringList lines = spell->getAnnotation().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        lines.append(announced);
        setCardAttrHelper(ges, playerId, ZoneNames::STACK, spell->getId(), AttrAnnotation,
                          lines.join(QLatin1Char('\n')));
        openCastChoice(spell, ges);
        return Response::RespOk;
    }
    if (pending.castChoice == PendingResolve::CastExtraCost) {
        // 17b: the additional cost is recorded on the spell; the payment reads it. Then the modes are asked, if any.
        bool ok = false;
        const int index = keys.isEmpty() ? -1 : keys.first().toInt(&ok);
        if (!ok || index < 0 || index >= pending.spec.options.size()) {
            return Response::RespContextError; // keep the question open
        }
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        spell->setExtraCostChoice(index);
        if (const serverrules::FaceChoice chosenFace =
                serverrules::chooseFace(*game->getRoom()->getServer()->getCardScriptLibrary(), spell)) {
            // KW-BARGAIN / KW-TEAMWORK / CASUALTY / CONSPIRE: "Don't pay" is final. "Pay" is only the plan: CostPayer
            // records it once the sacrifice or the tap is made. Without that it stays unknown, never paid.
            const rules::ExtraCostChoice answered =
                rules::ExtraCostChoice::forFace(chosenFace.script->faces[chosenFace.face]);
            if (answered.teamworkPower > 0) {
                spell->setTeamwork(index == 0 ? -1 : 0);
            } else if (answered.optional) {
                spell->setBargained(index == 0 ? -1 : 0);
            }
        }
        static const QString extraPrefix = QStringLiteral("Chosen additional cost: ");
        QStringList extraLines;
        for (const QString &line : spell->getAnnotation().split(QLatin1Char('\n'))) {
            if (!line.isEmpty() && !line.startsWith(extraPrefix)) {
                extraLines.append(line);
            }
        }
        extraLines.append(extraPrefix + texts.value(0, pending.spec.options.at(index).label));
        setCardAttrHelper(ges, playerId, ZoneNames::STACK, spell->getId(), AttrAnnotation,
                          extraLines.join(QLatin1Char('\n')));
        openCastChoice(spell, ges);
        return Response::RespOk;
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    spell->setCastModes(chosenKeys);
    if (game->getAutomateCardEffects()) {
        rejudgeArrows(game, this, spell);
    }
    // The chosen modes are shown to everyone through the card's annotation (cleared with the card's other state when
    // it leaves the stack).
    static const QString prefix = QStringLiteral("Chosen mode: ");
    QStringList lines;
    for (const QString &line : spell->getAnnotation().split(QLatin1Char('\n'))) {
        if (!line.isEmpty() && !line.startsWith(prefix)) {
            lines.append(line);
        }
    }
    lines.append(prefix + (texts.isEmpty() ? QStringLiteral("(none)") : texts.join(QStringLiteral(" / "))));
    setCardAttrHelper(ges, playerId, ZoneNames::STACK, spell->getId(), AttrAnnotation, lines.join(QLatin1Char('\n')));
    openCastChoice(spell, ges); // the splice offer, if any, is asked next
    return Response::RespOk;
}

namespace
{
enum class ChainManaPersistence
{
    None,
    All,
    Combat,
    Mixed,
};

ChainManaPersistence
resolveManaPersistence(const rules::CardScriptLibrary &library, const Server_Card *card, const QString &faceName)
{
    if (!card || card->getFaceDown()) {
        return ChainManaPersistence::None;
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, card, faceName);
    if (!choice) {
        return ChainManaPersistence::None;
    }
    const rules::CardFace &face = choice.script->faces[choice.face];
    QList<rules::ScriptAbility> queue;
    if (card->isOfferedTrigger()) {
        const int idx = card->getOfferedTrigger();
        if (idx == rules::kImmediateTriggerOffer) {
            const QString svar = card->getOfferedTriggerSvar().trimmed();
            if (face.svars.contains(svar)) {
                queue.append(rules::ScriptAbility::parse(face.svars.value(svar)));
            }
        } else if (idx >= 0 && idx < face.triggers.size()) {
            const QString exec = rules::PlayerLinkSpec(face.triggers[idx]).execute().trimmed();
            if (face.svars.contains(exec)) {
                queue.append(rules::ScriptAbility::parse(face.svars.value(exec)));
            }
        }
    } else if (card->isOfferedAbility()) {
        const int idx = card->getOfferedAbility();
        if (idx >= 0 && idx < face.abilities.size()) {
            queue.append(face.abilities[idx]);
        }
    } else {
        for (const rules::ScriptAbility &ab : face.abilities) {
            if (ab.kind == QLatin1String("SP")) {
                queue.append(ab);
                break;
            }
        }
    }
    bool anyPersistent = false;
    bool anyCombat = false;
    bool anyPlain = false;
    QSet<QString> visited;
    constexpr int kMaxLinks = 64;
    for (int i = 0; i < queue.size() && i < kMaxLinks; ++i) {
        const rules::ScriptAbility link = queue[i];
        if (!link.isValid()) {
            continue;
        }
        if (link.api == QLatin1String("Mana")) {
            if (rules::PlayerLinkSpec(link).persistentMana().trimmed() == QLatin1String("True")) {
                anyPersistent = true;
            } else if (rules::PlayerLinkSpec(link).combatMana().trimmed() == QLatin1String("True")) {
                anyCombat = true;
            } else {
                anyPlain = true;
            }
        }
        for (const char *key : {"SubAbility", "TrueSubAbility", "FalseSubAbility", "Execute"}) {
            const QString svar = rules::PlayerLinkSpec(link).named(QLatin1String(key)).trimmed();
            if (!svar.isEmpty() && !visited.contains(svar) && face.svars.contains(svar)) {
                visited.insert(svar);
                queue.append(rules::ScriptAbility::parse(face.svars.value(svar)));
            }
        }
        for (const QString &trimmed : rules::splitTrimmed(rules::PlayerLinkSpec(link).choices(), QLatin1Char(','))) {
            if (!trimmed.isEmpty() && !visited.contains(trimmed) && face.svars.contains(trimmed)) {
                visited.insert(trimmed);
                queue.append(rules::ScriptAbility::parse(face.svars.value(trimmed)));
            }
        }
    }
    if (anyPlain || (anyPersistent && anyCombat)) {
        // A pool that mixes kept and unkept mana, or two kinds of keeping, can't be told apart in the one record:
        // nothing is kept (as before).
        return anyPersistent || anyCombat ? ChainManaPersistence::Mixed : ChainManaPersistence::None;
    }
    if (anyCombat) {
        return ChainManaPersistence::Combat;
    }
    return anyPersistent ? ChainManaPersistence::All : ChainManaPersistence::None;
}

void recordPersistentManaFromResolve(Server_Game *game, ResolveRecord &record, ChainManaPersistence persistence)
{
    if (persistence != ChainManaPersistence::All && persistence != ChainManaPersistence::Combat) {
        return;
    }
    const bool combat = persistence == ChainManaPersistence::Combat;
    for (ResolveUndoStep &step : record.steps) {
        if (step.kind != ResolveUndoStep::Handler || step.handler != QLatin1String("Mana")) {
            continue;
        }
        step.data.insert(QStringLiteral("persistent"), true);
        if (combat) {
            step.data.insert(QStringLiteral("combat"), true);
        }
        auto *receiver = qobject_cast<Server_Player *>(game->getPlayers().value(step.playerId, nullptr));
        if (!receiver) {
            continue;
        }
        const QVariantList flat = step.data.value(QStringLiteral("pool")).toList();
        for (int i = 0; i + 1 < flat.size(); i += 2) {
            const int type = receiver->manaTypeForCounter(flat[i].toInt());
            if (type >= 0) {
                receiver->addPersistentMana(type, flat[i + 1].toInt());
                if (combat) {
                    receiver->addCombatMana(type, flat[i + 1].toInt());
                }
            }
        }
        receiver->syncPersistentMana();
    }
}
} // namespace

void Server_Player::drawThenManual(const PendingResolve &pending, const QString &why, GameEventStorage &ges)
{
    if (pending.paused) { // F1-6: the first part has run already; there is nothing to plan again
        resolvepause::finishPausedResolve(game, pending, Event_PromptClosed::CANCELLED, why, ges);
        return;
    }
    const GameEventStorage::ResolvedByScope resolvedBy(ges, playerId, pending.resolvedById);
    ges.setResolvingCard(pending.cardId);
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_Card *card = stack ? stack->getCard(pending.cardId) : nullptr;
    if (!library || !card || conceded || game->getPendingResolve()) {
        return;
    }
    const ChainManaPersistence persistence = resolveManaPersistence(*library, card, pending.faceName);
    ResolveRecord record;
    const auto beforeCapture = undoentries::recordBeforeForCapture(game);
    PromptCursor cursor(pending.answers);
    cursor.truncateAtReveal = true;
    QString warning;
    const QString reason = CardEffectResolver(game, resolverControllerFor(game, card, this), *library)
                               .resolve(card, stack, ges, &record, &warning, &cursor, pending.faceName);
    if (!reason.isEmpty() || !cursor.truncated) {
        undoentries::discardRecordBefore(game, beforeCapture);
        return; // nothing was drawn: the spell waits on the stack as it did
    }
    record.beforeCapture = beforeCapture;
    record.resolvedById = pending.resolvedById;
    recordPersistentManaFromResolve(game, record, persistence);
    game->pushResolveRecord(record);
    gaplog::noteResolveGap(game, QStringLiteral("pick:unanswered"), pending.cardName, {}, {}, why,
                           QStringLiteral("resolve")); // GAP-LOG-2
    // The warning can name a card too, so the whole text is checked.
    game->enqueuePromptNotice(
        pending,
        QStringLiteral("%1 (the question was not answered: %2); the spell stays on the stack").arg(warning, why),
        [&](const QString &cardName, const QString &reasonText) {
            Event_GameLogNotice event;
            event.set_card_name(cardName.toStdString());
            event.set_card_id(card->getId());
            event.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            event.set_reason(reasonText.toStdString());
            return event;
        },
        ges);
}

void Server_Player::markRiderAsked(int tokenId, bool asked)
{
    for (ManaRecord &record : manaHistory) {
        if (record.riderTokenId == tokenId) {
            record.riderAsked = asked;
        }
    }
}

void Server_Player::clearTappedNote(int tokenId)
{
    for (auto it = manaHistory.rbegin(); it != manaHistory.rend(); ++it) {
        if (it->kind == ManaRecord::PayCost && it->cardId == tokenId) {
            it->tappedNoted = false;
            return;
        }
    }
}

Response::ResponseCode Server_Player::advanceResolve(Server_Card *card,
                                                     Server_CardZone *stack,
                                                     const QList<QStringList> &answers,
                                                     GameEventStorage &ges,
                                                     const QString &faceName,
                                                     int resolvedById)
{
    const GameEventStorage::ResolvedByScope resolvedBy(ges, playerId, resolvedById);
    ges.setResolvingCard(card->getId());
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    const QString cardName = effecthandlers::sourceLabelOf(card);
    const ChainManaPersistence persistence = resolveManaPersistence(*library, card, faceName);
    ResolveRecord record;
    const auto beforeCapture = undoentries::recordBeforeForCapture(game);
    PromptCursor cursor(answers);
    cursor.canPause = true;
    const auto historyBefore = game->getTurnHistory(); // F1-6: a paused record is pushed by a later command
    const int historyEpoch = game->getTurnHistoryEpoch();
    QString partialWarning;
    const int promptBefore = game->getPendingResolve() ? game->getPendingResolve()->promptId : -1;
    const QString reason = CardEffectResolver(game, resolverControllerFor(game, card, this), *library)
                               .resolve(card, stack, ges, &record, &partialWarning, &cursor, faceName);
    record.beforeCapture = beforeCapture;
    Event_GameLogNotice event;
    event.set_card_name(cardName.toStdString());
    if (!reason.isEmpty()) {
        if (game->getPendingResolve()) {
            // an earlier answer no longer fits the board
            game->closePrompt(Event_PromptClosed::STALE, reason, ges);
            return Response::RespContextError;
        }
        // GAP-LOG-3: the resolve wrapper is the one recording point for its refusal.
        undoentries::discardRecordBefore(game, beforeCapture);
        game->enqueueRefusal(gaplog::resolveRefusedNotice(-1, cardName, {}, reason, true), playerId, nullptr, ges,
                             Server_Game::RefusalAbout::Resolve);
        return Response::RespContextError;
    }
    record.resolvedById = resolvedById;
    recordPersistentManaFromResolve(game, record, persistence);
    // Only the answered prompt is closed: a question the resolve itself opened (madness, a shock land that entered)
    // stays open.
    const PendingResolve *opened = game->getPendingResolve();
    if (opened && opened->promptId == promptBefore) {
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        // F2-5: a discard the owner just picked a madness result for was queued while this answer was still open
        if (!cursor.needed.valid && !cursor.paused) { // a paused resolve asks its own question first
            askNextMadness(ges);
        }
    }
    // Read before the branches below: a finished resolve has taken the token off the stack.
    markRiderAsked(card->getId(), cursor.paused != nullptr || cursor.needed.valid);
    if (cursor.paused) {
        cursor.paused->record = record;
        cursor.paused->record.turnHistoryBefore = historyBefore;
        cursor.paused->record.turnHistoryEpoch = historyEpoch;
        if (!cursor.paused->record.beforeCapture) {
            cursor.paused->record.beforeCapture = undoentries::currentCommandBefore(game);
        }
        PendingResolve pending;
        pending.promptId = game->newPromptId();
        pending.casterId = playerId;
        pending.resolvedById = resolvedById;
        pending.cardId = card->getId();
        pending.cardName = cardName;
        pending.faceName = faceName;
        pending.answers = answers;
        pending.beforeCapture = cursor.paused->record.beforeCapture;
        pending.paused = cursor.paused;
        pending.deadline = game->promptDeadline();
        resolvepause::askPausedPick(game, pending, ges);
        return Response::RespOk;
    }
    if (cursor.needed.valid) {
        PendingResolve pending;
        pending.promptId = game->newPromptId();
        pending.casterId = playerId;
        pending.resolvedById = resolvedById;
        pending.cardId = card->getId();
        pending.cardName = cardName;
        pending.faceName = faceName;
        pending.beforeCapture = record.beforeCapture;
        pending.responderId = cursor.needed.responderId >= 0 ? cursor.needed.responderId : playerId;
        pending.answers = answers;
        pending.spec = cursor.needed;
        pending.revealsDraw = cursor.revealsDraw;
        pending.deadline = game->promptDeadline();
        game->openPrompt(pending, ges);
        return Response::RespOk;
    }
    game->pushResolveRecord(record);
    game->openDeferredEnterPrompt(ges); // a shock land the resolve itself put onto the battlefield
    if (!partialWarning.isEmpty()) {
        event.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        event.set_reason(partialWarning.toStdString());
    } else {
        event.set_notice_type(Event_GameLogNotice::CARD_RESOLVED);
    }
    game->enqueueRefusal(event, playerId, nullptr, ges, Server_Game::RefusalAbout::Resolve);
    return Response::RespOk;
}

Response::ResponseCode Server_Player::cmdQueryValidTargets(const Command_QueryValidTargets &cmd,
                                                           ResponseContainer &rc,
                                                           GameEventStorage & /*ges*/)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    const QString zoneName =
        cmd.has_zone() && !cmd.zone().empty() ? QString::fromStdString(cmd.zone()) : QString(ZoneNames::STACK);
    if (zoneName != QLatin1String(ZoneNames::STACK) && zoneName != QLatin1String(ZoneNames::HAND)) {
        return Response::RespInvalidData;
    }
    Server_CardZone *zone = zones.value(zoneName);
    const Server_Card *card = zone ? zone->getCard(cmd.card_id()) : nullptr;
    if (!card) {
        return Response::RespNameNotFound;
    }

    auto *re = new Response_ValidTargets;
    {
        serverrules::BoardEvalScope evalScope(game, *library);
        CardEffectResolver(game, resolverControllerFor(game, card, this), *library).validTargets(card, *re);
    }
    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdPromptResponse(const Command_PromptResponse &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    const PendingResolve *current = game->spliceOfferById(int(cmd.prompt_id()));
    const bool spliceOffer = current != nullptr;
    if (spliceOffer && current->responderId != playerId && !isJudge()) {
        return Response::RespContextError; // the same answer as for a prompt that does not exist
    }
    if (!spliceOffer) {
        current = game->getPendingResolve();
    }
    if (conceded || !current || static_cast<quint32>(current->promptId) != cmd.prompt_id()) {
        return Response::RespContextError;
    }
    if (current->responderId != playerId) {
        // The caster or a judge may still cancel a question someone else has to answer.
        if (!cmd.cancel() || (current->casterId != playerId && !isJudge())) {
            return Response::RespFunctionNotAllowed;
        }
    }
    const PendingResolve pending = *current;
    if (cmd.cancel() && spliceOffer) {
        game->closeSpliceOffer(pending.promptId, Event_PromptClosed::CANCELLED, QStringLiteral("cancelled"), ges);
        return Response::RespOk;
    }
    if (cmd.cancel()) {
        game->closePrompt(Event_PromptClosed::CANCELLED, QStringLiteral("cancelled"), ges);
        if (pending.spec.declinesOffer) {
            // OFFER-TARGET: declining the target of an offered trigger declines the trigger; the ability token leaves
            // the stack and nothing else changes.
            effectsupport::withdrawOffers(game, {{pending.casterId, pending.cardId}}, ges, true);
        }
        return Response::RespOk;
    }

    // Answers are indexes into the options the server listed; anything else changes nothing.
    QStringList keys;
    if (pending.spec.kind == PromptSpec::Divide) {
        // One amount per option, in the order listed: each at least min, together exactly total.
        if (cmd.amount_size() != pending.spec.options.size()) {
            return Response::RespContextError;
        }
        qint64 sum = 0;
        for (const qint32 amount : cmd.amount()) {
            if (amount < pending.spec.min || amount > pending.spec.total - sum) {
                return Response::RespContextError;
            }
            sum += amount;
            keys.append(QString::number(amount));
        }
        if (sum != pending.spec.total) {
            return Response::RespContextError;
        }
    } else if (pending.spec.kind == PromptSpec::PickText) {
        // N1: one typed card name. It is looked up in the library and stored as that card's own name; an unknown or
        // disallowed name changes nothing and leaves the prompt open.
        const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
        if (!library || !cmd.has_text() || cmd.option_size() != 0 || cmd.amount_size() != 0) {
            return Response::RespContextError;
        }
        const rules::NamedCardResult named =
            rules::resolveTypedCardName(*library, QString::fromStdString(cmd.text()), pending.spec.nameFilter);
        if (named.status == rules::NamedCardResult::Unknown) {
            return Response::RespNameNotFound;
        }
        if (named.status != rules::NamedCardResult::Ok) {
            return Response::RespContextError;
        }
        keys.append(named.name);
    } else if (pending.spec.kind == PromptSpec::PickAmounts) {
        // One amount per option, each in [0, option.max], sum in [min, max].
        if (cmd.amount_size() != pending.spec.options.size()) {
            return Response::RespContextError;
        }
        qint64 sum = 0;
        for (int i = 0; i < cmd.amount_size(); ++i) {
            const qint32 amount = cmd.amount(i);
            if (amount < pending.spec.options[i].minAmount || amount > pending.spec.options[i].max) {
                return Response::RespContextError;
            }
            sum += amount;
            keys.append(QString::number(amount));
        }
        if (sum < pending.spec.min || sum > pending.spec.max) {
            return Response::RespContextError;
        }
    } else {
        if (cmd.option_size() > pending.spec.max) {
            return Response::RespContextError; // before the keys are collected: a repeatable spec has no other bound
        }
        for (const quint32 index : cmd.option()) {
            if (index >= quint32(pending.spec.options.size()) ||
                (!pending.spec.repeatable && keys.contains(pending.spec.options[index].key))) {
                return Response::RespContextError;
            }
            keys.append(pending.spec.options[index].key);
        }
        if (keys.size() < pending.spec.min || !pending.spec.withinBudget(keys)) {
            return Response::RespContextError;
        }
    }

    if (spliceOffer) {
        return answerSpliceOffer(pending, keys, ges);
    }
    if (pending.paused) {
        return resolvepause::answerPausedPick(game, pending, keys, ges);
    }
    if (pending.altCostRequest) {
        return answerAltCostPay(pending, keys, ges);
    }
    if (pending.madness) {
        return answerMadness(pending, keys, ges);
    }
    if (pending.miracle) {
        return answerMiracle(pending, keys, ges);
    }
    if (pending.crewNeeded >= 0) {
        return answerCrewCost(pending, keys, ges);
    }
    if (pending.castChoice != PendingResolve::NoCastChoice) {
        return answerCastChoice(pending, keys, ges);
    }
    if (pending.enterCopy) {
        return answerEnterCopy(game, pending, keys, ges); // a card entering as a copy, not a spell on the stack
    }
    if (pending.openingHand) {
        return game->answerOpeningHand(pending, keys, ges);
    }
    if (pending.optionalUntap) {
        return game->answerOptionalUntap(pending, keys, ges);
    }
    if (pending.enterTapUnlessLife > 0 || pending.enterTapUnlessReveal) {
        return game->answerEnterTapUnlessLife(pending, keys, ges);
    }
    auto *caster = qobject_cast<Server_Player *>(game->getPlayers().value(pending.casterId, nullptr));
    Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
    Server_Card *card = stack ? stack->getCard(pending.cardId) : nullptr;
    if (!card || caster->getConceded()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the spell is no longer on the stack"), ges);
        return Response::RespContextError;
    }
    QList<QStringList> answers = pending.answers;
    answers.append(keys);
    return caster->advanceResolve(card, stack, answers, ges, pending.faceName, pending.resolvedById);
}

Response::ResponseCode
Server_Player::cmdUndoResolve(const Command_UndoResolve &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const auto fail = [&](const QString &spellName, const QString &why) {
        Event_GameLogNotice event;
        event.set_notice_type(Event_GameLogNotice::UNDO_RESOLVE_FAILED);
        if (!spellName.isEmpty()) {
            event.set_card_name(spellName.toStdString());
        }
        event.set_reason(why.toStdString());
        game->enqueueRefusal(event, playerId, nullptr, ges, Server_Game::RefusalAbout::Resolve);
    };
    // #2088: a face-down spell is named only to its controller and a judge (CR 708.6); everyone else gets the
    // placeholder, and the named copy never leaves the private event.
    const auto enqueueNotice = [&](const Event_GameLogNotice &event, const ResolveRecord &record, bool maySeeName) {
        const GameEventStorage::ResolvedByScope aboutSpell(ges, -1, -1);
        QList<QPair<int, int>> undone{{record.casterPlayerId, record.spellCardId}};
        for (const ResolveRecord &member : record.members) {
            undone.append({member.casterPlayerId, member.spellCardId});
        }
        ges.setUndone(record.id, undone);
        game->enqueueRefusal(event, playerId, nullptr, ges, Server_Game::RefusalAbout::Resolve,
                             record.spellNameHidden && maySeeName ? QStringLiteral("a face-down spell") : QString());
    };
    // F1-6: a resolve waiting for its last pick is not in the history yet; undo takes back what it did so far.
    const bool paused = resolvepause::isPaused(game);
    if (!paused && !game->hasUndoEntries()) {
        fail({}, QStringLiteral("there is no resolved spell to undo"));
        return Response::RespContextError;
    }
    // UNDO-S4: a rewind that ran after every asked player approved it skips the caster checks below.
    const bool approved = rewindvote::approvedRunActive(game);
    // True when the rewind from history index @p firstIndex holds other players' entries: it is not run, a request
    // asks them instead (@p gateResponse is the answer). An own-only rewind runs, and cancels a pending request.
    Response::ResponseCode gateResponse = Response::RespOk;
    const auto askOthers = [&](int firstIndex, int targetId) {
        if (approved || paused) {
            return false;
        }
        const QMap<int, int> owners =
            isJudge() ? QMap<int, int>() : rewindvote::otherOwners(game, playerId, firstIndex);
        if (owners.isEmpty()) {
            rewindvote::cancelOnAction(game, playerId, ges);
            return false;
        }
        gateResponse = rewindvote::open(game, playerId, targetId, firstIndex, owners, ges);
        return true;
    };

    // #3713: checked before anyone is asked and before anything changes, so a longer rewind doesn't stop halfway.
    const auto losesPaidAbility = [&](int firstIndex) {
        const QString why = paused ? QString() : undoentries::paidAbilityInTheWay(game, firstIndex, playerId);
        if (!why.isEmpty()) {
            fail({}, why);
        }
        return !why.isEmpty();
    };

    // QOL-UNDO-TO-POINT: how many records, newest first, this command takes back.
    int count = 1;
    if (cmd.has_to_record_id()) {
        if (paused) {
            fail({}, QStringLiteral("answer or undo the resolve that is waiting first"));
            return Response::RespContextError;
        }
        const int index = game->findResolveRecord(cmd.to_record_id());
        if (index < 0) {
            fail({}, QStringLiteral("that resolve is not in the history"));
            return Response::RespContextError;
        }
        count = game->resolveRecordCount() - index;
        if (losesPaidAbility(index)) {
            return Response::RespContextError;
        }
        if (askOthers(index, cmd.to_record_id())) {
            return gateResponse;
        }
        // All or nothing: everyone in the range must be allowed before anything changes.
        bool onlySnapshots = true;
        for (int i = index; i < game->resolveRecordCount(); ++i) {
            const ResolveRecord &queued = game->resolveRecordAt(i);
            if (undoentries::needsApprovalFrom(queued, playerId) && !isJudge() && !approved) {
                fail(queued.displayName(false), QStringLiteral("only the caster or a judge can undo this resolve"));
                return Response::RespFunctionNotAllowed;
            }
            onlySnapshots = onlySnapshots && queued.kind == ResolveRecord::Snapshot;
        }
        // A long rewind over Snapshot entries only: the keyframe taken before the oldest one is the state to go back
        // to.
        if (onlySnapshots && count > 1 && undoentries::restoreKeyframeBefore(game, game->resolveRecordAt(index).id)) {
            Event_GameLogNotice event;
            event.set_notice_type(Event_GameLogNotice::RESOLVE_UNDONE);
            event.set_card_name(game->resolveRecordAt(index).spellName.toStdString());
            const GameEventStorage::ResolvedByScope aboutSpell(ges, -1, -1);
            QList<QPair<int, int>> undone;
            for (int i = index; i < game->resolveRecordCount(); ++i) {
                const ResolveRecord &gone = game->resolveRecordAt(i);
                undone.append({gone.casterPlayerId, gone.spellCardId});
                for (const ResolveRecord &member : gone.members) {
                    undone.append({member.casterPlayerId, member.spellCardId});
                }
            }
            ges.setUndone(game->resolveRecordAt(index).id, undone);
            for (int done = 0; done < count; ++done) {
                game->popResolveRecord();
            }
            ges.enqueueGameEvent(event, playerId);
            game->markRewindResync();
            return Response::RespOk;
        }
    } else if (losesPaidAbility(game->resolveRecordCount() - 1)) {
        return Response::RespContextError;
    } else if (askOthers(game->resolveRecordCount() - 1, -1)) {
        return gateResponse;
    }

    const auto takeBackPersistentMana = [this](const ResolveRecord &undone) {
        for (const ResolveUndoStep &step : undone.steps) {
            if (step.kind == ResolveUndoStep::Handler && step.handler == QLatin1String("Mana") &&
                step.data.value(QStringLiteral("persistent")).toBool()) {
                if (auto *receiver = qobject_cast<Server_Player *>(game->getPlayers().value(step.playerId, nullptr))) {
                    const QVariantList flat = step.data.value(QStringLiteral("pool")).toList();
                    const bool combat = step.data.value(QStringLiteral("combat")).toBool();
                    for (int i = 0; i + 1 < flat.size(); i += 2) {
                        const int type = receiver->manaTypeForCounter(flat[i].toInt());
                        if (type >= 0) {
                            receiver->addPersistentMana(type, -flat[i + 1].toInt());
                            if (combat) {
                                receiver->addCombatMana(type, -flat[i + 1].toInt());
                            }
                        }
                    }
                    receiver->syncPersistentMana();
                }
            }
        }
    };

    // #3746: a rewind over payments is all or nothing, so the game is kept as it is before the first step.
    const int eventsBefore = int(ges.getGameEventList().size());
    std::optional<undoentries::KeptGame> kept;
    undoentries::PaymentUndo payments;
    payments.rewind = count > 1;
    if (payments.rewind && undoentries::anyManaHistory(game)) {
        payments.stuckPlayers = undoentries::playersWithStuckMana(game);
        kept.emplace(game);
    }
    QList<ResolveRecord> taken;

    for (int done = 0; done < count; ++done) {
        const std::shared_ptr<resolvepause::PausedResolve> pausedState =
            paused ? game->getPendingResolve()->paused : nullptr;
        // A copy: popping the record below must not leave this dangling.
        const ResolveRecord record = pausedState ? pausedState->record : game->lastUndoEntry();
        const bool maySeeName = record.casterPlayerId == playerId || isJudge();
        if (undoentries::needsApprovalFrom(record, playerId) && !isJudge() && !approved) {
            game->releaseTakenRecords(taken);
            fail(record.displayName(false), QStringLiteral("only the caster or a judge can undo the last resolve"));
            return Response::RespFunctionNotAllowed;
        }

        const QString spellName = record.displayName(maySeeName);
        const bool combatDamage = record.kind == ResolveRecord::CombatDamage;
        // A record with hand-written steps is put back atomically: if its delta cannot be reconciled after the steps
        // ran, the game goes back to how it was before the undo (#4364).
        std::optional<undoentries::KeptGame> stepKept;
        const int stepEventsBefore = int(ges.getGameEventList().size());
        const bool reconcileMain = !paused && record.kind != ResolveRecord::Snapshot && record.delta;
        const bool pausedReconcile = paused && bool(record.beforeCapture);
        if (reconcileMain || pausedReconcile) {
            stepKept.emplace(game);
        }
        // UNDO-S3: an entry of a command that made no record is undone by applying its reverse delta.
        QString reason = paused ? resolvepause::undoPausedResolve(game, ges)
                         : record.kind == ResolveRecord::Snapshot
                             ? undoentries::undoEntryWithPayments(game, record, payments, ges)
                         : combatDamage ? CombatResolver::undo(game, record, ges)
                                        : CardEffectResolver::undo(game, record, ges);
        bool reconciledChange = false;
        if (reason.isEmpty() && reconcileMain) {
            reason = undoentries::reconcileRecord(game, record, &stepKept->before(), &reconciledChange);
        }
        // G1b: a resolve-N or resolve-all is one unit; the earlier members come back newest first.
        for (auto member = record.members.rbegin(); reason.isEmpty() && member != record.members.rend(); ++member) {
            std::optional<gamestate::GameStateSnapshot> memberBefore;
            if (member->delta) {
                memberBefore.emplace(gamestate::GameStateSnapshot::capture(game));
            }
            reason = CardEffectResolver::undo(game, *member, ges);
            if (reason.isEmpty() && member->delta) {
                bool memberChanged = false;
                reason = undoentries::reconcileRecord(game, *member, &*memberBefore, &memberChanged);
                reconciledChange = reconciledChange || memberChanged;
            }
        }
        if (reason.isEmpty() && (reconciledChange || (record.kind == ResolveRecord::Snapshot && !paused))) {
            game->markRewindResync();
        }
        Event_GameLogNotice event;
        event.set_card_name(spellName.toStdString());
        if (!reason.isEmpty()) {
            if (stepKept && stepKept->putBack()) {
                ges.dropEventsAfter(stepEventsBefore);
            }
            gaplog::noteResolveGap(game, QStringLiteral("refused:undo"), spellName, {}, {}, reason,
                                   QStringLiteral("undo")); // GAP-LOG-3
            // An undo to a point stops at the blocking record; what was already taken back stays undone, unless
            // payments are part of it.
            if (kept && !taken.isEmpty() && payments.seen && kept->putBack()) {
                taken.clear(); // they are in the history again
                ges.dropEventsAfter(eventsBefore);
            }
            game->releaseTakenRecords(taken);
            event.set_notice_type(Event_GameLogNotice::UNDO_RESOLVE_FAILED);
            event.set_reason(reason.toStdString());
            enqueueNotice(event, record, maySeeName);
            return Response::RespContextError;
        }

        // A reconciled record's mana group (persistent mana included) is already put back by its delta.
        if (!record.delta && !(paused && record.beforeCapture)) {
            takeBackPersistentMana(record);
        }
        for (auto member = record.members.rbegin(); member != record.members.rend(); ++member) {
            if (!member->delta) {
                takeBackPersistentMana(*member);
            }
        }

        if (!paused) {
            taken.append(game->takeResolveRecord());
        }
        event.set_notice_type(combatDamage ? Event_GameLogNotice::COMBAT_DAMAGE_UNDONE
                                           : Event_GameLogNotice::RESOLVE_UNDONE);
        enqueueNotice(event, record, maySeeName);
    }
    game->releaseTakenRecords(taken);
    undoentries::noteRewind(game);
    return Response::RespOk;
}

Response::ResponseCode Server_Player::cycleFromHand(const Command_ActivateAbility &cmd, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *hand = zones.value(ZoneNames::HAND);
    Server_CardZone *grave = zones.value(ZoneNames::GRAVE);
    if (cmd.zone() != ZoneNames::HAND || !library || !hand || !grave) {
        return Response::RespFunctionNotAllowed;
    }
    Server_Card *card = hand->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }
    const QString cardName = effecthandlers::sourceLabelOf(card);
    Event_GameLogNotice event;
    event.set_card_name(cardName.toStdString());
    event.set_card_id(card->getId());
    const CyclingCheck check = checkCycling(*library, card, static_cast<int>(cmd.ability_index()));
    if (!check.reason.isEmpty()) {
        game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::HAND, check.reason, true),
                             playerId, card, ges);
        return check.unsupported ? Response::RespFunctionNotAllowed : Response::RespContextError;
    }
    // CAST-RESTRICT: cycling is an activated ability, so CantBeActivated (split second) reaches it in the hand.
    {
        static const rules::ScriptAbility cyclingAbility = rules::LinkBuilder("AB", "Cycling").build();
        if (const QString forbidden = serverrules::activationRefusal(game, *library, playerId, card, &cyclingAbility);
            !forbidden.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:cycling"), cardName, {},
                                   QStringLiteral("CantBeActivated"), forbidden, QStringLiteral("activate"));
            game->enqueueRefusal(
                gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::HAND, forbidden, true), playerId, card,
                ges);
            return Response::RespContextError;
        }
    }

    QStringList issues;
    if (cmd.pay_cost()) {
        CostPayRequest request;
        request.hasCost = true;
        request.purposeKind = rules::SpendPurpose::Ability; // cycling is an activated ability (CR 702.29a)
        request.cost = check.cost;
        const CostPayResult paid = CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
        if (paid.outcome != CostPayResult::Paid) {
            // Nothing was spent or moved: the cycle waits until the cost can be paid.
            QStringList why = texts(paid.issues);
            if (!paid.reason.isEmpty()) {
                why.prepend(paid.reason);
            }
            if (why.isEmpty()) {
                why << QStringLiteral("the cycling cost was not paid");
            }
            gaplog::noteResolveGap(game, QStringLiteral("refused:cost-pay"), card->getName(), {}, {},
                                   why.join(QStringLiteral("; ")),
                                   QStringLiteral("cost")); // GAP-LOG-3
            game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::HAND,
                                                              why.join(QStringLiteral("; ")), true),
                                 playerId, card, ges);
            return Response::RespContextError;
        }
        recordManaAction(paid.record);
        undoentries::keepEntry(game, playerId,
                               manaActionsRecorded); // Undo mana refuses it: the card is not on the stack
        issues << texts(paid.issues);
    } else {
        issues << QStringLiteral("cost not checked or paid; pay it by hand or send pay_cost");
    }

    QStringList cyclingKinds = activationKindsOfCost(check.cost);
    cyclingKinds.append(QStringLiteral("Cycling"));
    noteAbilityActivated(this, *library, card, nullptr, cyclingKinds); // CS10: AbilityCast
    // What a "when you cycle" trigger needs is read now: the card is a new object in the graveyard afterwards.
    TriggerEvent cycled;
    cycled.kind = rules::TriggerSpec::Event::Cycled;
    serverrules::applyPublicIdentity(cycled, card);
    cycled.controllerId = playerId;
    cycled.ownerId = playerId;
    cycled.turnPlayerId = game->turn().getActivePlayer();
    cycled.facts = serverrules::factsOf(*library, card, true);
    const QString providerId = card->getProviderId();
    const QString activeFace = card->getActiveFace();

    // MADNESS-MORE: a cycled card with madness is exiled instead (the discard is a cost, so the replacement is read
    // through the same move verdict as any discard; a blocker or another replacement keeps the graveyard move).
    Server_CardZone *exileZone = zones.value(ZoneNames::EXILE);
    const int cycledId = card->getId();
    bool toMadness = false;
    if (exileZone && (!game->getPendingResolve() || game->getPendingResolve()->madness)) {
        effectsupport::AutomatedMoveOptions moveOptions;
        moveOptions.cycled = true;
        moveOptions.forCost = true; // cycling's discard is a cost
        const effectsupport::MoveVerdict verdict =
            effectsupport::automatedMove(*library, serverrules::livePlayers(game), card, this, this,
                                         QStringLiteral("Hand"), QStringLiteral("Graveyard"), moveOptions)
                .verdict;
        toMadness = effectsupport::madnessExile(verdict, card, false);
    }
    CardToMove move;
    move.set_card_id(cycledId);
    if (mutators::moveCard(this, ges, hand, {&move}, toMadness ? exileZone : grave, 0, 0) != Response::RespOk) {
        return Response::RespContextError;
    }
    {
        // A cycled card is discarded as a cost; the card is a new object in the graveyard now.
        Server_Card *gone = nullptr;
        if (toMadness) {
            gone = exileZone->getCard(cycledId);
            if (gone) {
                gone->setMadness(Server_Card::MadnessPending);
                queueMadness(cycledId);
            }
        } else {
            gone = grave->getCards().isEmpty() ? nullptr : grave->getCards().last();
        }
        if (gone && gone->getName() == cardName) {
            game->noteDiscard(gone, playerId);
        }
    }
    game->noteTriggerEvent(cycled);
    int drawn = 0;
    if (check.search) {
        // TypeCycling: the search is an ability on the stack, resolved (and its pick asked) like any other.
        Server_CardZone *stack = zones.value(ZoneNames::STACK);
        if (stack) {
            const QString annotation =
                QStringLiteral("Ability: %1cycling: search your library for a %1 card. Resolve to "
                               "run it, or move it away to decline.")
                    .arg(check.cardType)
                    .left(MAX_TEXT_LENGTH);
            Server_Card *source = grave->getCards().isEmpty() || toMadness ? nullptr : grave->getCards().last();
            Server_Card *token = effectsupport::createAbilityOffer(
                this, stack, {cardName, providerId}, annotation,
                AbilityTokenMark{source && source->getName() == cardName ? source : nullptr, -1,
                                 rules::kTypeCyclingOfferBase + check.searchIndex},
                ges);
            token->setActiveFace(activeFace);
            token->setOfferedTriggerSvar(check.grantedLine);
        }
    } else {
        int draws = 1;
        int loseLife = 0;
        if (game->getAutomateCardEffects()) {
            effectsupport::DrawCheckContext dctx;
            dctx.isCycling = true;
            const effectsupport::OutsideDraw drawPlan = effectsupport::planDrawOutside(game, *library, this, dctx);
            if (drawPlan.kind == effectsupport::OutsideDraw::Refused) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:cycling-draw"), drawPlan.cardName, {},
                                       drawPlan.api, drawPlan.reason, QStringLiteral("cycling"));
                issues << drawPlan.reason;
                draws = 0;
            } else if (drawPlan.kind == effectsupport::OutsideDraw::OnStack) {
                // CY1: a replacement body changes this draw, so it waits on the stack as the ability's own effect
                // (CR 702.29a) and resolves through the ordinary Draw arm, where the body is run and undone.
                draws = 0;
                Server_CardZone *stack = zones.value(ZoneNames::STACK);
                if (stack) {
                    const QString annotation =
                        QStringLiteral("Ability: Cycling: draw a card. Resolve to run it, or move it away to decline.");
                    Server_Card *offer = effectsupport::createAbilityOffer(
                        this, stack, {cardName, providerId}, annotation,
                        AbilityTokenMark{nullptr, -1, rules::kImmediateTriggerOffer}, ges);
                    offer->setOfferedTriggerSvar(effecthandlers::kCyclingDrawSvar);
                    issues << QStringLiteral("the draw is on the stack");
                } else {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:cycling-draw"), cardName, {}, {},
                                           QStringLiteral("no stack to hold the draw"), QStringLiteral("cycling"));
                    issues << QStringLiteral("the draw could not be put on the stack; draw by hand");
                }
            } else {
                draws = drawPlan.draws;
                loseLife = drawPlan.loseLife;
            }
        }
        if (draws > 0) {
            // A cycling draw is a draw like any other (CR 121.1).
            drawn = drawCardsWithUndo(ges, draws).drawnCardIds.size();
        }
        if (loseLife > 0) {
            mutators::changeLife(this, ges, -loseLife);
        }
    }
    event.set_notice_type(Event_GameLogNotice::CYCLED);
    event.set_zone_name(ZoneNames::GRAVE);
    event.set_value(drawn);
    event.set_reason(issues.join(QStringLiteral("; ")).toStdString());
    ges.enqueueGameEvent(event, playerId);
    if (toMadness) {
        askNextMadness(ges); // after the draw or search: the card waits in exile for its owner's answer
    }
    return Response::RespOk;
}

Response::ResponseCode Server_Player::unearthFromGrave(const Command_ActivateAbility &cmd, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *grave = zones.value(ZoneNames::GRAVE);
    Server_CardZone *table = zones.value(ZoneNames::TABLE);
    if (cmd.zone() != ZoneNames::GRAVE || !library || !grave || !table) {
        return Response::RespFunctionNotAllowed;
    }
    Server_Card *card = grave->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }
    const QString cardName = effecthandlers::sourceLabelOf(card);
    Event_GameLogNotice event;
    event.set_card_name(cardName.toStdString());
    event.set_card_id(card->getId());

    QString refusal;
    bool unsupported = true;
    rules::AltCastSpec spec;
    const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
    // Yixlid Jailer: a card in a graveyard with no abilities has no printed Unearth. A granted one is judged by its
    // own timestamp against the removal (CR 613.7), so it is read before the loss refuses.
    const AbilityLoss graveLoss = card->getFaceDown() || !game->getAutomateCardEffects()
                                      ? AbilityLoss{}
                                      : abilityLossInGraveyardOf(game, *library, card);
    if (card->getFaceDown()) {
        refusal = QStringLiteral("face-down cards are unearthed by hand");
    } else if (!choice.script) {
        refusal = QStringLiteral("no card script for this card");
    } else if (!choice) {
        refusal = QStringLiteral("split card: unearth the half you mean by hand");
    } else {
        if (graveLoss.kind == AbilityLossKind::None) {
            spec = rules::AltCastSpec::firstSupported(choice.script->faces[choice.face], rules::AltCastSpec::Unearth);
        }
        if (spec.kind == rules::AltCastSpec::None) {
            // GRAVEYARD-KEYWORDS: an Unearth a battlefield static gives the card in the graveyard.
            spec = grantedGraveyardAltOf(game, *library, card, rules::AltCastSpec::Unearth);
        }
        if (spec.kind == rules::AltCastSpec::None) {
            if (graveLoss.kind == AbilityLossKind::Lost) {
                refusal = QStringLiteral("%1 has lost all abilities").arg(cardName);
                unsupported = false;
            } else if (graveLoss.kind == AbilityLossKind::Unknown) {
                refusal = QStringLiteral("%1 may have lost its abilities; unearth it by hand").arg(cardName);
            } else {
                refusal = QStringLiteral("this card has no unearth the server can run");
                unsupported = false;
                for (const QString &line : choice.script->faces[choice.face].keywords) {
                    unsupported |= rules::AltCastSpec::parse(line).kind == rules::AltCastSpec::Unearth;
                }
            }
        }
    }
    if (!refusal.isEmpty()) {
        if (unsupported) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:unearth"), cardName, QStringLiteral("unearth"), {},
                                   refusal,
                                   QStringLiteral("activate")); // GAP-LOG-2
        }
        ges.enqueueGameEvent(gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::GRAVE, refusal, true),
                             playerId);
        return unsupported ? Response::RespFunctionNotAllowed : Response::RespContextError;
    }
    // CAST-RESTRICT: unearth is an activated ability, so CantBeActivated (split second) reaches it in the graveyard.
    {
        static const rules::ScriptAbility unearthAbility = rules::LinkBuilder("AB", "Unearth").build();
        if (const QString forbidden = serverrules::activationRefusal(game, *library, playerId, card, &unearthAbility);
            !forbidden.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:unearth"), cardName, {},
                                   QStringLiteral("CantBeActivated"), forbidden, QStringLiteral("activate"));
            ges.enqueueGameEvent(
                gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::GRAVE, forbidden, true), playerId);
            return Response::RespContextError;
        }
    }

    QStringList issues;
    bool paidNow = false;
    if (cmd.pay_cost()) {
        CostPayRequest request;
        request.hasCost = true;
        request.purposeKind = rules::SpendPurpose::Ability; // unearth is an activated ability (CR 702.84a)
        request.cost = spec.cost;
        const CostPayResult paid = CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
        if (paid.outcome != CostPayResult::Paid) {
            QStringList why = texts(paid.issues);
            if (!paid.reason.isEmpty()) {
                why.prepend(paid.reason);
            }
            if (why.isEmpty()) {
                why << QStringLiteral("the unearth cost was not paid");
            }
            gaplog::noteResolveGap(game, QStringLiteral("refused:cost-pay"), card->getName(), {}, {},
                                   why.join(QStringLiteral("; ")),
                                   QStringLiteral("cost")); // GAP-LOG-3
            ges.enqueueGameEvent(gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::GRAVE,
                                                              why.join(QStringLiteral("; ")), true),
                                 playerId);
            return Response::RespContextError;
        }
        recordManaAction(paid.record);
        paidNow = true;
        issues << texts(paid.issues);
    } else {
        issues << QStringLiteral("cost not checked or paid; pay it by hand or send pay_cost");
    }

    noteAbilityActivated(this, *library, card, nullptr, activationKindsOfCost(spec.cost)); // CS10: AbilityCast
    effectsupport::moveCards(ges, this, grave, {card}, table, 0);
    if (table->getCard(card->getId()) != card) {
        return Response::RespContextError;
    }
    card->setUnearthed(true);
    EndStepDuty exileDuty; // CR 702.84a: "exile it at the beginning of the next end step"
    exileDuty.playerId = playerId;
    exileDuty.cardId = card->getId();
    exileDuty.setCard(card);
    exileDuty.action = static_cast<int>(rules::TokenEffect::EndStep::Exile);
    exileDuty.source = QString::fromLatin1(Server_Game::UNEARTH_DUTY);
    game->addEndStepDuty(exileDuty);
    EndOfTurnBuff haste;
    haste.targetPlayerId = playerId;
    haste.targetCardId = card->getId();
    haste.sourceName = cardName;
    haste.addKeywords = {QStringLiteral("Haste")};
    effecthandlers::addBuffsRecordedByCaller(game, {haste});
    // UNEARTH-UNDO: the activation is one undoable unit. Its record is the payment's (or an empty one when the cost
    // was not paid here), completed with what the undo has to take back besides the mana.
    ManaRecord undo = paidNow ? manaHistory.last() : ManaRecord();
    undo.kind = ManaRecord::Unearth;
    undo.cardId = card->getId();
    undo.cardName = cardName;
    undo.unearthTurnEpoch = game->getTurnEpoch();
    undo.unearthZoneChanges = card->getZoneChanges();
    undo.unearthHaste = game->buffs().getEotBuffs().last(); // the stamped buff, as the undo must remove it
    if (paidNow) {
        manaHistory.last() = undo;
    } else {
        recordManaAction(undo);
    }
    game->recomputeStatics(ges);

    event.set_card_id(card->getId());
    event.set_source_card_id(card->getId());
    event.set_notice_type(Event_GameLogNotice::ABILITY_ACTIVATED);
    event.set_zone_name(ZoneNames::TABLE);
    event.set_value(-1);
    issues.prepend(QStringLiteral("unearth"));
    event.set_reason(issues.join(QStringLiteral("; ")).toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

bool Server_Player::lastPaymentIsFor(int spellId) const
{
    return !manaHistory.isEmpty() && manaHistory.last().kind == ManaRecord::PayCost &&
           manaHistory.last().cardId == spellId;
}

bool Server_Player::undoLastPaymentFor(int spellId, GameEventStorage &ges)
{
    if (!lastPaymentIsFor(spellId) || !ManaTapper::undo(game, this, manaHistory.last(), ges).isEmpty()) {
        return false;
    }
    manaHistory.removeLast();
    return true;
}

Response::ResponseCode Server_Player::castPreparedFromTable(const Command_ActivateAbility &cmd, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *table = zones.value(ZoneNames::TABLE);
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_CardZone *grave = zones.value(ZoneNames::GRAVE);
    if (cmd.zone() != ZoneNames::TABLE || !library || !table || !stack || !grave) {
        return Response::RespFunctionNotAllowed;
    }
    // Only the permanent's controller casts it: a permanent that changed control is on the new controller's
    // battlefield.
    Server_Card *card = table->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }
    const QString cardName = effecthandlers::sourceLabelOf(card);
    Event_GameLogNotice event;
    event.set_card_name(cardName.toStdString());
    event.set_card_id(card->getId());

    // CR 723.2b, 723.3c: the copy has the characteristics of the prepare spell of what the permanent is copying, never
    // the exceptions a copy effect gave the permanent.
    QString refusal;
    bool unsupported = false;
    QString spellName;
    if (card->getFaceDown()) {
        refusal = QStringLiteral("face-down permanents are cast by hand");
        unsupported = true;
    } else if (!card->isPrepared()) {
        refusal = QStringLiteral("%1 is not prepared").arg(cardName);
    } else if (!card->getTokenScript().isEmpty()) {
        refusal = QStringLiteral("%1 has no prepare spell").arg(cardName);
    } else {
        const auto lookup = library->find(card->getCopyOf().isEmpty() ? card->getName() : card->getCopyOf());
        if (!lookup || lookup.script->alternateMode != QLatin1String("Prepare")) {
            refusal = QStringLiteral("%1 has no prepare spell the server knows").arg(cardName);
            unsupported = true;
        } else {
            for (const rules::CardFace &face : lookup.script->faces) {
                if (spellName.isEmpty() && face.prepareSpell) {
                    spellName = face.name;
                }
            }
            if (spellName.isEmpty()) {
                refusal = QStringLiteral("%1 has no prepare spell the server knows").arg(cardName);
                unsupported = true;
            }
        }
    }
    if (!refusal.isEmpty()) {
        if (unsupported) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:prepared-cast"), cardName, QStringLiteral("prepare"),
                                   {}, refusal, QStringLiteral("activate")); // GAP-LOG-2
        }
        ges.enqueueGameEvent(gaplog::resolveRefusedNotice(card->getId(), cardName, ZoneNames::TABLE, refusal, true),
                             playerId);
        return unsupported ? Response::RespFunctionNotAllowed : Response::RespContextError;
    }

    // The copy is a token on the stack with only the prepare spell's characteristics. It is taken away again (it never
    // existed as far as the board is concerned) when casting is refused.
    const QString annotation = QStringLiteral("Copy of %1 (prepare spell)").arg(spellName);
    Server_Card *copy =
        createTokenCard(stack, {spellName, card->getProviderId()}, stack->getCards().size(), 0, annotation, true, ges);
    copy->setCopyOf(spellName);
    copy->setActiveFace(spellName);
    copy->setCastInfo(ZoneNames::EXILE, 0); // CR 723.3c: the copy is cast from exile
    copy->setCastOption(QStringLiteral("copy"));
    copy->setCastInOwnMainPhase(game->turn().getActivePlayer() == getPlayerId() &&
                                (game->turn().getActivePhase() == 3 || game->turn().getActivePhase() == 9));
    const int copyId = copy->getId();
    auto dropCopy = [&]() {
        CardToMove gone;
        gone.set_card_id(copyId);
        mutators::moveCard(this, ges, stack, {&gone}, grave, 0, 0);
    };
    auto refuseCast = [&](const QString &why, Event_GameLogNotice::NoticeType type) {
        dropCopy();
        gaplog::noteResolveGap(game, QStringLiteral("refused:prepared-cast"), cardName, QStringLiteral("prepare"), {},
                               why,
                               QStringLiteral("cost")); // GAP-LOG-3
        event.set_notice_type(type);
        event.set_zone_name(ZoneNames::TABLE); // the notice's card is the prepared permanent
        event.set_reason(why.toStdString());
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    };

    // CAST-RESTRICT: a "can't cast" static forbids it, as for any cast.
    if (const QString why = serverrules::castRestriction(game, *library, playerId, copy, ZoneNames::EXILE);
        !why.isEmpty()) {
        return refuseCast(why, Event_GameLogNotice::CAST_RESTRICTED);
    }
    QStringList issues;
    if (const QString why = serverrules::castTimingRefusal(game, *library, playerId, copy); !why.isEmpty()) {
        // FLASH-TIMING: advisory, as for any cast (manual play always works); the spell stays on the stack.
        Event_GameLogNotice advice;
        advice.set_notice_type(Event_GameLogNotice::CAST_RESTRICTED);
        advice.set_card_id(copyId);
        advice.set_card_name(spellName.toStdString());
        advice.set_reason(why.toStdString());
        ges.enqueueGameEvent(advice, playerId);
    }

    bool paidNow = false;
    if (cmd.pay_cost()) {
        CostPayRequest request;
        request.hasX = cmd.has_x();
        request.x = cmd.x();
        const CostPayResult paid = CostPayer(game, this, library).pay(copy, request, manaHistory, &ges);
        if (paid.outcome != CostPayResult::Paid) {
            QStringList why = texts(paid.issues);
            if (!paid.reason.isEmpty()) {
                why.prepend(paid.reason);
            }
            if (why.isEmpty()) {
                why << QStringLiteral("the cost of the prepare spell was not paid");
            }
            return refuseCast(why.join(QStringLiteral("; ")), Event_GameLogNotice::RESOLVE_REFUSED);
        }
        paidNow = true;
        recordManaAction(paid.record);
        // What the payment itself set off (life paid) is offered now and kept with the payment: undoing only the
        // payment withdraws it, and undoing the cast undoes the payment. The cast triggers below belong to the cast.
        QList<QPair<int, int>> paymentOffers;
        game->offerTriggers(ges, &paymentOffers);
        addOffersToLastMana(paymentOffers);
        issues << texts(paid.issues);
    } else {
        issues << QStringLiteral("cost not checked or paid; pay it by hand or send pay_cost");
    }

    // CR 601.2i, 723.3c: the permanent stops being prepared as the spell becomes cast.
    card->setPrepared(false);

    // The cast counts as one (history, "spells cast this turn", storm) and sets off "whenever you cast" triggers, as a
    // cast from any other zone does (see moveCard).
    game->noteCastForChoice(playerId, copyId);
    TriggerEvent cast;
    cast.kind = rules::TriggerSpec::Event::SpellCast;
    cast.subject = copy;
    serverrules::applyPublicIdentity(cast, copy);
    cast.controllerId = playerId;
    cast.turnPlayerId = game->turn().getActivePlayer();
    cast.spell = serverrules::spellFactsOf(*library, copy, true);
    cast.eventCmc = cast.spell.card.cmcKnown ? cast.spell.card.cmc : -1;
    cast.castHistory = game->recordSpellCast(playerId, cast.spell);
    if (const auto history = game->getTurnHistory(); history && !history->castsTruncated) {
        cast.eventAmount = int(history->casts.size());
    }
    game->noteTriggerEvent(cast);

    // One unit: undoing the resolve record puts `prepared` back, takes the copy off the stack and takes the payment
    // back.
    ResolveRecord record;
    record.noSpell = true;
    record.casterPlayerId = playerId;
    record.spellName = spellName;
    ResolveUndoStep step = effecthandlers::handlerStep(QStringLiteral("AlterAttribute"), playerId, card->getId());
    step.data.insert(QStringLiteral("castPrepared"), true);
    step.data.insert(QStringLiteral("copyId"), copyId);
    step.data.insert(QStringLiteral("paid"), paidNow);
    record.steps.append(step);
    game->pushResolveRecord(record);
    // An activate command offers no "whenever you cast" triggers by itself, so offer them here; undo withdraws them
    // with the rest of the cast.
    QList<QPair<int, int>> offers;
    game->offerTriggers(ges, &offers);
    if (!offers.isEmpty()) {
        game->addOffersToLastResolve(offers);
    }

    event.set_notice_type(Event_GameLogNotice::ABILITY_ACTIVATED);
    event.set_source_card_id(card->getId());
    event.set_card_id(copyId);
    event.set_zone_name(ZoneNames::STACK);
    event.set_value(-1);
    issues.prepend(QStringLiteral("cast the copy of the prepare spell"));
    event.set_reason(issues.join(QStringLiteral("; ")).toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

Response::ResponseCode Server_Player::unlockRoomDoor(const Command_ActivateAbility &cmd, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *table = zones.value(ZoneNames::TABLE);
    Server_Card *card = table ? table->getCard(cmd.card_id()) : nullptr;
    if (!library || !card) {
        return Response::RespNameNotFound;
    }
    const QString door = QString::fromStdString(cmd.unlock_door());
    Event_GameLogNotice event;
    event.set_card_id(card->getId());
    event.set_zone_name(ZoneNames::TABLE);
    auto refuse = [&](const QString &why, Response::ResponseCode code) {
        game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), {}, ZoneNames::TABLE, why), playerId, card,
                             ges);
        return code;
    };
    const auto lookup = library->find(card->getName());
    if (card->getFaceDown() || !card->getCopyOf().isEmpty() || !card->getTokenScript().isEmpty() || !lookup ||
        !lookup.script->isSplit()) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:unlock-door"), card->getName(), QStringLiteral("room"), {},
                               QStringLiteral("not a Room the server can read"), QStringLiteral("activate"));
        return refuse(QStringLiteral("this is not a Room whose doors the server can read"), Response::RespContextError);
    }
    const int faceIndex = lookup.script->faceIndex(door);
    if (faceIndex < 0) {
        return refuse(QStringLiteral("%1 is not a door of this Room").arg(door), Response::RespContextError);
    }
    if (!lookup.script->faces[faceIndex]
             .types.split(QLatin1Char(' '), Qt::SkipEmptyParts)
             .contains(QStringLiteral("Room"))) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:unlock-door"), card->getName(), QStringLiteral("room"), {},
                               QStringLiteral("not a Room the server can read"), QStringLiteral("activate"));
        return refuse(QStringLiteral("this is not a Room whose doors the server can read"), Response::RespContextError);
    }
    if (card->getUnlockedDoors().contains(door)) {
        return refuse(QStringLiteral("%1 is already unlocked").arg(door), Response::RespContextError);
    }
    if (cmd.pay_cost()) {
        const int phase = game->turn().getActivePhase(); // the two main phases are 3 and 9
        if (game->turn().getActivePlayer() != playerId || (phase != 3 && phase != 9) ||
            !game->stack().getStackOrder().isEmpty()) {
            return refuse(QStringLiteral("unlocking a door is a special action: only in your main phase with an empty "
                                         "stack"),
                          Response::RespContextError);
        }
    }
    ManaRecord record;
    QString spent;
    QString unlockChangedBy;
    if (cmd.pay_cost()) {
        CostPayRequest request;
        request.hasCost = true;
        request.purposeKind = rules::SpendPurpose::Other; // a special action (CR 116.2)
        const PlotStatics unlockStatics = unlockStaticsFor(game, *library, this);
        const rules::Cost baseCost = rules::Cost::parse(lookup.script->faces[faceIndex].manaCost);
        request.cost = rules::applyCostModifiers(baseCost, unlockStatics.mods);
        const QString changedBy = unlockStatics.names.join(QStringLiteral(", "));
        // Only a cost that really changed is attributed (a discount floored at {0} generic changes nothing).
        if (request.cost.mana.manaValue() != baseCost.mana.manaValue() || unlockStatics.unknown) {
            unlockChangedBy = changedBy;
        }
        if (unlockStatics.unknown) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:unlock-cost"), card->getName(), QStringLiteral("room"),
                                   {},
                                   QStringLiteral("an unlock cost change the server can't price (%1)").arg(changedBy),
                                   QStringLiteral("activate"));
            return refuse(QStringLiteral("pay the unlock cost by hand: a cost change from %1 applies").arg(changedBy),
                          Response::RespContextError);
        }
        const CostPayResult paid = CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
        if (paid.outcome != CostPayResult::Paid) {
            QStringList why = texts(paid.issues);
            if (!unlockChangedBy.isEmpty()) {
                why.append(QStringLiteral("cost changed by %1").arg(unlockChangedBy));
            }
            if (!paid.reason.isEmpty()) {
                why.prepend(paid.reason);
            }
            if (why.isEmpty()) {
                why << QStringLiteral("the door's cost was not paid");
            }
            return refuse(why.join(QStringLiteral("; ")), Response::RespContextError);
        }
        record = paid.record;
        spent = paid.spend.spend.toString();
    }
    const QString faceBefore = card->getActiveFace();
    const QStringList doorsBefore = card->getUnlockedDoors();
    if (cmd.pay_cost()) {
        record.cardId = card->getId();
        record.cardName = card->getName();
        record.unlockedRecorded = true;
        record.unlockedDoor = door;
        record.doorsBefore = doorsBefore;
        record.doorFaceBefore = faceBefore;
        recordManaAction(record);
    }
    // The Room shows the door it unlocks; the same note as a Command_SetCardAttr face switch fires DoorUnlocked and,
    // for the second door, FullyUnlock (CR 709.5i).
    const Response::ResponseCode response =
        setCardAttrHelper(ges, playerId, ZoneNames::TABLE, card->getId(), AttrActiveFace, door);
    if (response == Response::RespOk) {
        game->noteDoorUnlocked(card);
        if (doorsBefore.size() < 2 && card->getUnlockedDoors().size() >= 2) {
            game->noteCardEvent(rules::TriggerSpec::Event::FullyUnlock, card);
        }
        game->noteTransformed(card, faceBefore, Server_Game::TransformBy::Rules);
        if (cmd.pay_cost()) {
            // What the unlock set off is kept with the payment: undoing the payment withdraws the offers.
            QList<QPair<int, int>> unlockOffers;
            game->offerTriggers(ges, &unlockOffers);
            addOffersToLastMana(unlockOffers);
            event.set_notice_type(Event_GameLogNotice::COST_PAID);
            event.set_card_name(effecthandlers::nameOf(card).toStdString());
            QString note = QStringLiteral("unlock %1: %2").arg(door, spent);
            if (!unlockChangedBy.isEmpty()) {
                note += QStringLiteral(" (cost changed by %1)").arg(unlockChangedBy);
            }
            event.set_reason(note.toStdString());
            ges.enqueueGameEvent(event, playerId);
        }
    }
    return response;
}

Response::ResponseCode
Server_Player::cmdActivateAbility(const Command_ActivateAbility &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    if (cmd.ignore_effect()) {
        return payToIgnoreEffect(cmd, ges);
    }
    if (cmd.has_unlock_door()) {
        return unlockRoomDoor(cmd, ges);
    }
    if (cmd.cycle()) {
        return cycleFromHand(cmd, ges);
    }
    if (cmd.unearth()) {
        return unearthFromGrave(cmd, ges);
    }
    if (cmd.cast_prepared()) {
        return castPreparedFromTable(cmd, ges);
    }
    // ACTIVATION-ZONE: abilities that say ActivationZone$ run from hand, graveyard or exile too; activateAbility
    // refuses any zone the script does not name.
    if (cmd.zone() != ZoneNames::TABLE && cmd.zone() != ZoneNames::HAND && cmd.zone() != ZoneNames::GRAVE &&
        cmd.zone() != ZoneNames::EXILE && cmd.zone() != ZoneNames::COMMAND) {
        return Response::RespFunctionNotAllowed;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    Server_CardZone *table = zones.value(QString::fromStdString(cmd.zone()));
    if (cmd.player_id() >= 0 && cmd.player_id() != playerId) {
        // PUMP-ACTIVATOR: another player's battlefield permanent; activateAbility allows it only for `Activator$
        // Player`.
        auto *owner = qobject_cast<Server_Player *>(game->getPlayer(cmd.player_id()));
        table = owner && cmd.zone() == ZoneNames::TABLE && !cmd.has_ability_key()
                    ? owner->getZones().value(ZoneNames::TABLE)
                    : nullptr;
    }
    Server_Card *card = table ? table->getCard(cmd.card_id()) : nullptr;
    if (!card) {
        return Response::RespNameNotFound;
    }

    const AbilityActivation result =
        cmd.has_ability_key() && !cmd.ability_key().empty()
            ? activateGrantedAbility(this, *library, card, QString::fromStdString(cmd.ability_key()), ges)
            : activateAbility(this, *library, card, static_cast<int>(cmd.ability_index()), ges, cmd.pay_cost());
    Event_GameLogNotice event;
    event.set_card_name(result.cardName.toStdString());
    if (!result.token) {
        game->enqueueRefusal(
            gaplog::resolveRefusedNotice(card->getId(), result.cardName, table->getName(), result.reason, true),
            playerId, card, ges);
        return result.unsupported ? Response::RespFunctionNotAllowed : Response::RespContextError;
    }

    QStringList issues;
    if (!result.advisory.isEmpty()) {
        issues << result.advisory;
    }
    // What the activation itself set off ("whenever you activate") belongs to the activation, which stays on the stack
    // when only the payment is undone; it is held back here and offered after the payment, unattached to it.
    QList<TriggerEvent> activationEvents;
    bool paymentOffered = false;
    // A cost of only {T} has nothing to choose, so it is paid without pay_cost (CR 602.2b). Without pay_cost there is
    // no payment record: the tap belongs to the activation, whose own undo entry takes both back. A source that is
    // tapped already (by hand, before activating) is taken as having paid.
    const bool paysOwnTap = !cmd.pay_cost() && result.tapOnlyCost && serverrules::canPayOwnTap(this, *library, card) &&
                            CostPayer(game, this, library).costsOnlyOwnTap(result.token, manaHistory);
    if (paysOwnTap) {
        mutators::setCardTapped(this, ges, card, true, true);
    } else if (cmd.pay_cost() || result.loyaltyOnlyCost) {
        activationEvents = game->takeTriggerEvents();
        // The same automatic payment as Command_PayCost with no choices: paid only when there is one way to. A loyalty
        // cost has nothing to choose, so it is always paid here (CR 606.4); the client sends no pay_cost for it.
        CostPayRequest payRequest;
        payRequest.hasX = cmd.has_x();
        payRequest.x = cmd.x();
        const CostPayResult paid = CostPayer(game, this, library).pay(result.token, payRequest, manaHistory, &ges);
        if (paid.outcome == CostPayResult::Paid) {
            recordManaAction(paid.record);
            // What the payment set off (a sacrifice, life paid, counters removed) is kept with the payment: undoing
            // only the payment withdraws it.
            QList<QPair<int, int>> paymentOffers;
            game->offerTriggers(ges, &paymentOffers);
            addOffersToLastMana(paymentOffers);
            paymentOffered = true;
        } else {
            issues << QStringLiteral("cost not paid; pay it by hand or with Command_PayCost");
        }
        issues << texts(paid.issues);
        if (!paymentOffered) {
            game->setTriggerEvents(activationEvents + game->takeTriggerEvents()); // the command offers them as before
            activationEvents.clear();
        }
    }
    event.set_notice_type(Event_GameLogNotice::ABILITY_ACTIVATED);
    event.set_card_id(result.token->getId());
    event.set_source_card_id(card->getId());
    event.set_zone_name(ZoneNames::STACK);
    event.set_value(static_cast<int>(cmd.ability_index()));
    event.set_reason(issues.join(QStringLiteral("; ")).toStdString());
    ges.enqueueGameEvent(event, playerId);
    if (result.crewNeeded >= 0 && !openCrewPrompt(card, result.token, result.crewNeeded, result.crewOptions, ges)) {
        // The cost cannot be asked for, so it cannot be paid: the activation does not happen.
        CardToMove move;
        move.set_card_id(result.token->getId());
        Server_CardZone *grave = zones.value(ZoneNames::GRAVE);
        mutators::moveCard(this, ges, zones.value(ZoneNames::STACK), {&move}, grave, 0, 0);
        return Response::RespContextError;
    }
    if (paymentOffered) {
        game->setTriggerEvents(activationEvents);
        game->offerTriggers(ges); // not kept with the payment: the ability stays on the stack when it is undone
    }
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdTapForMana(const Command_TapForMana &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    // The battlefield, or the hand or graveyard for an ability activated from there (`ActivationZone$`).
    const QString zoneName = cmd.has_zone() ? QString::fromStdString(cmd.zone()) : QString(ZoneNames::TABLE);
    if (zoneName != ZoneNames::TABLE && zoneName != ZoneNames::HAND && zoneName != ZoneNames::GRAVE) {
        return Response::RespContextError;
    }
    Server_CardZone *sourceZone = zones.value(zoneName);
    Server_Card *card = sourceZone ? sourceZone->getCard(cmd.card_id()) : nullptr;
    if (!card) {
        return Response::RespNameNotFound;
    }

    if (const QString forbidden = serverrules::activationRefusal(game, *library, playerId, card, nullptr);
        !forbidden.isEmpty()) {
        // CAST-RESTRICT: CantBeActivated reaches mana abilities too (ValidSA$ Activated).
        Event_GameLogNotice refusal;
        refusal.set_card_name(serverrules::publicIdentityOf(card).name.toStdString());
        refusal.set_notice_type(Event_GameLogNotice::MANA_REFUSED);
        refusal.set_reason(forbidden.toStdString());
        game->enqueueRefusal(refusal, playerId, card, ges);
        return Response::RespContextError;
    }
    QStringList choice;
    for (const std::string &pick : cmd.choice()) {
        choice << QString::fromStdString(pick);
    }
    const QString cardName = effecthandlers::sourceLabelOf(card);
    ManaTapper tapper(game, this, *library);
    tapper.setSacrificeChoice(cmd.sacrifice_card_id()); // MANA-SAC
    if (cmd.has_spend()) {                              // cockatrice-commander#1164
        const ServerInfo_ManaPool &p = cmd.spend();
        tapper.setSpendChoice(rules::ManaPool{p.w(), p.u(), p.b(), p.r(), p.g(), p.c()});
    }
    const ManaTapResult result =
        tapper.tap(card, cmd.ability_index(), choice, ges, QString::fromStdString(cmd.ability_key()));

    auto *re = new Response_TapForMana;
    re->set_card_id(card->getId());
    re->set_ability_index(result.abilityIndex);
    if (!result.abilityKey.isEmpty()) {
        re->set_ability_key(result.abilityKey.toStdString());
    }
    re->set_amount(result.amount);
    re->set_restriction_not_tracked(result.restricted);
    for (const QString &option : result.options) {
        re->add_options(option.toStdString());
    }
    for (const int candidate : result.sacrificeCandidates) {
        re->add_sacrifice_candidates(candidate);
    }
    for (const rules::ManaPool &spend : result.spendOptions) {
        ServerInfo_ManaPool *pb = re->add_spend_options();
        pb->set_w(spend.at(0));
        pb->set_u(spend.at(1));
        pb->set_b(spend.at(2));
        pb->set_r(spend.at(3));
        pb->set_g(spend.at(4));
        pb->set_c(spend.at(5));
    }
    for (const ManaChoiceOption &opt : result.detailedOptions) {
        Response_TapForMana::Option *pb = re->add_detailed_options();
        pb->set_ability_index(opt.abilityIndex);
        if (!opt.abilityKey.isEmpty()) {
            pb->set_ability_key(opt.abilityKey.toStdString());
        }
        pb->set_mana(opt.mana.toStdString());
        pb->set_amount(opt.amount);
        if (opt.selfDamage > 0) {
            pb->set_self_damage(opt.selfDamage);
        }
        if (opt.lifeCost > 0) {
            pb->set_life_cost(opt.lifeCost);
        }
        if (!opt.sacrificeCost.isEmpty()) {
            pb->set_sacrifice_cost(opt.sacrificeCost.toStdString());
            costinfo::fillCostParts(opt.sacrificeCostRaw, pb->mutable_sacrifice_cost_parts(), cardName);
        }
        if (!opt.manaCost.isEmpty()) {
            pb->set_mana_cost(opt.manaCost.toStdString());
        }
        if (opt.sacrificesSelf) {
            pb->set_sacrifices_self(true);
        }
        if (opt.triggerDamage > 0) {
            pb->set_trigger_damage(opt.triggerDamage);
        }
    }
    Event_GameLogNotice event;
    event.set_card_name(cardName.toStdString());
    switch (result.status) {
        case ManaTapResult::NeedsChoice:
            re->set_needs_choice(true);
            rc.setResponseExtension(re);
            return Response::RespOk;
        case ManaTapResult::Refused:
            re->set_reason(result.reason.toStdString());
            rc.setResponseExtension(re);
            event.set_notice_type(Event_GameLogNotice::MANA_REFUSED);
            event.set_reason(result.reason.toStdString());
            game->enqueueRefusal(event, playerId, card, ges);
            return result.unsupported ? Response::RespFunctionNotAllowed : Response::RespContextError;
        case ManaTapResult::Done:
            break;
    }
    recordManaAction(result.record);
    rc.setResponseExtension(re);
    event.set_notice_type(Event_GameLogNotice::MANA_ADDED);
    event.set_value(result.amount);
    event.set_reason(result.produced.toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

Response::ResponseCode
Server_Player::cmdUndoMana(const Command_UndoMana & /*cmd*/, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    Event_GameLogNotice event;
    if (manaHistory.isEmpty()) {
        event.set_notice_type(Event_GameLogNotice::UNDO_MANA_FAILED);
        event.set_reason("there is no mana to undo");
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    }
    const ManaRecord record = manaHistory.last();
    const QString reason = ManaTapper::undo(game, this, record, ges);
    event.set_card_name(record.cardName.toStdString());
    if (!reason.isEmpty()) {
        event.set_notice_type(Event_GameLogNotice::UNDO_MANA_FAILED);
        event.set_reason(reason.toStdString());
        refusedManaUndo =
            std::make_shared<const gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
        // A permanent tapped for the mana may be face down.
        game->enqueueRefusal(event, playerId, nullptr, ges, Server_Game::RefusalAbout::Resolve);
        return Response::RespContextError;
    }
    manaHistory.removeLast();
    refusedManaUndo.reset();
    event.set_notice_type(Event_GameLogNotice::MANA_UNDONE);
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

namespace
{
void fillManaPool(ServerInfo_ManaPool *out, const rules::ManaPool &pool)
{
    out->set_w(pool.w);
    out->set_u(pool.u);
    out->set_b(pool.b);
    out->set_r(pool.r);
    out->set_g(pool.g);
    out->set_c(pool.c);
}
} // namespace

Response::ResponseCode
Server_Player::cmdPayCost(const Command_PayCost &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    QString previewZone;
    Server_Card *spell = nullptr;
    if (cmd.has_zone() && !cmd.zone().empty()) {
        const QString requestedZone = QString::fromStdString(cmd.zone());
        if (requestedZone != QLatin1String(ZoneNames::STACK)) {
            if (!cmd.preview()) {
                return Response::RespInvalidCommand;
            }
            previewZone = requestedZone;
            Server_CardZone *sourceZone = zones.value(previewZone);
            spell = sourceZone ? sourceZone->getCard(cmd.card_id()) : nullptr;
        }
    }
    if (previewZone.isEmpty()) {
        Server_CardZone *stack = zones.value(ZoneNames::STACK);
        spell = stack ? stack->getCard(cmd.card_id()) : nullptr;
    }
    if (!spell) {
        return Response::RespNameNotFound;
    }
    // MODES-AT-CAST / SPLICE: the cast's questions come before its payment; paying early would miss a cost the
    // answer adds (a splice, an extra mode). A preview is still answered with what is known.
    if (!cmd.preview()) {
        if (game->spliceOfferFor(playerId, spell->getId())) {
            auto *re = new Response_PayCost;
            re->set_status(Response_PayCost::UNSUPPORTED);
            re->add_reasons("cost:splice");
            costinfo::addIssue(re,
                               serverProse(QStringLiteral("cast.choose_splice"),
                                           QStringLiteral("choose the splice alternative first")),
                               {});
            rc.setResponseExtension(re);
            return Response::RespContextError;
        }
        if (!game->getPendingResolve() && previewZone.isEmpty() && spell->getExtraCostChoice() < 0 &&
            !spell->getFaceDown() && !spell->isOfferedAbility() && !spell->isOfferedTrigger()) {
            // A required "sacrifice or discard" question that was lost (another question was open, it timed out or it
            // was cancelled) is asked again.
            const rules::CardScriptLibrary *scripts = game->getRoom()->getServer()->getCardScriptLibrary();
            const serverrules::FaceChoice chosen =
                scripts ? serverrules::chooseFace(*scripts, spell) : serverrules::FaceChoice();
            if (chosen) {
                const rules::ExtraCostChoice extra = rules::ExtraCostChoice::forFace(chosen.script->faces[chosen.face]);
                if (extra.isSupported() && !extra.optional) {
                    openCastChoice(spell, ges);
                }
            }
        }
        if (!game->getPendingResolve() && previewZone.isEmpty() && castNumberUnanswered(spell)) {
            openCastChoice(spell, ges); // a lost number question is asked again
        }
        if (const PendingResolve *pending = game->getPendingResolve()) {
            if (pending->castChoice != PendingResolve::NoCastChoice && pending->cardId == spell->getId()) {
                auto *re = new Response_PayCost;
                re->set_status(Response_PayCost::UNSUPPORTED);
                if (pending->castChoice == PendingResolve::CastModes) {
                    re->add_reasons("cost:modes");
                    costinfo::addIssue(re,
                                       serverProse(QStringLiteral("cast.choose_modes_first"),
                                                   QStringLiteral("choose the modes first")),
                                       {});
                } else if (pending->castChoice == PendingResolve::CastExtraCost) {
                    re->add_reasons("cost:extra-choice");
                    costinfo::addIssue(re,
                                       serverProse(QStringLiteral("cast.choose_additional_cost"),
                                                   QStringLiteral("choose the additional cost first")),
                                       {});
                } else if (pending->castChoice == PendingResolve::CastNumber) {
                    re->add_reasons("cost:announce");
                    costinfo::addIssue(re,
                                       serverProse(QStringLiteral("cast.announce_number"),
                                                   QStringLiteral("announce the number first")),
                                       {});
                }
                rc.setResponseExtension(re);
                return Response::RespContextError;
            }
        }
    }
    int previewTax = 0;
    if (!previewZone.isEmpty() && game->getCommanderRules() && spell->isCommander() &&
        previewZone == QLatin1String(ZoneNames::COMMAND)) {
        if (const Server_Counter *tax = counters.value(getCommanderTaxCounterId(spell), nullptr)) {
            previewTax = tax->getCount();
        }
    }
    const QString previewActiveFace = cmd.has_active_face() ? QString::fromStdString(cmd.active_face()) : QString();
    CastPreviewOverlay previewScope(game, spell);
    if (spell && !previewZone.isEmpty()) {
        previewScope.previewCastInfo(previewZone, previewTax);
        if (!previewActiveFace.isEmpty()) {
            previewScope.previewFace(previewActiveFace);
        }
    }

    CostPayRequest request;
    request.preview = cmd.preview();
    request.hasPayment = cmd.has_payment();
    if (request.hasPayment) {
        const ServerInfo_ManaPool &p = cmd.payment();
        request.payment = rules::ManaPool{p.w(), p.u(), p.b(), p.r(), p.g(), p.c()};
    }
    // F4-S4: `force` means something only together with a chosen payment.
    request.understandsRefusal = cmd.understands_restriction_refusal();
    request.force = cmd.force() && request.hasPayment;
    request.hasLife = cmd.has_life();
    request.life = cmd.life();
    request.hasX = cmd.has_x();
    request.x = cmd.x();
    request.hasKicks = cmd.has_kicks();
    request.kicks = cmd.kicks();
    request.options.setFlag(CastOption::Buyback, cmd.buyback());
    if (cmd.has_alt_cost()) {
        request.requested = CastChoice{cmd.alt_cost() ? CastMode::Alternative : CastMode::Normal};
    }
    request.hasCastOption = cmd.has_cast_option() && !cmd.cast_option().empty();
    request.castOption = QString::fromStdString(cmd.cast_option());
    for (const Command_PayCost::Source &source : cmd.sources()) {
        CostPayRequest::Tap tap;
        tap.cardId = source.card_id();
        tap.abilityIndex = source.ability_index();
        tap.abilityKey = QString::fromStdString(source.ability_key());
        for (const std::string &pick : source.choice()) {
            tap.choice << QString::fromStdString(pick);
        }
        request.taps.append(tap);
    }
    for (const google::protobuf::int32 id : cmd.excluded_source_ids()) {
        request.excludedSourceIds.insert(id);
    }

    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (library && !cmd.preview() && !spell->getCastFromZone().isEmpty()) {
        // CAST-RESTRICT: the automated cast step refuses a spell a CantBeCast static forbids; the move to the stack
        // itself is never refused (it only posts CAST_RESTRICTED), so manual play still works.
        const QString &castFrom = spell->getCastFromZone();
        const bool alreadyCounted =
            !spell->getFaceDown() && (castFrom == ZoneNames::HAND || castFrom == ZoneNames::COMMAND);
        // CR 712.11a: a Disturb / More Than Meets the Eye cast is the back face, so the restrictions and timing grants
        // judge the back face, not the front face the card sits as (the payer flips the face only once it pays).
        QString why;
        bool altTiming = request.wantsAlternative();
        if (library && request.hasCastOption && !spell->getFaceDown() && !spell->isOfferedAbility() &&
            !spell->isOfferedTrigger()) {
            const QList<serverrules::CastOption> opts = serverrules::castOptionsFor(game, *library, this, spell);
            for (const serverrules::CastOption &opt : opts) {
                if (opt.key == request.castOption) {
                    altTiming = opt.kind == serverrules::CastOptionKind::Alternative ||
                                opt.kind == serverrules::CastOptionKind::GrantedAlternative;
                    break;
                }
            }
        }
        {
            CastPreviewOverlay backFaceCheck(game, spell); // the face goes back when the checks are done
            if (altTiming && !spell->getFaceDown()) {
                const serverrules::FaceChoice chosenFace = serverrules::chooseFace(*library, spell);
                if (chosenFace && chosenFace.face == 0 && chosenFace.script->faces.size() > 1 &&
                    chosenFace.script->alternateMode == QLatin1String("DoubleFaced")) {
                    const QList<rules::AlternativeCostStatic> alts =
                        rules::AlternativeCostStatic::forSpell(chosenFace.script->faces[0]);
                    if (alts.size() == 1 && alts.first().castBack) {
                        backFaceCheck.previewFace(chosenFace.script->faces[1].name);
                    }
                }
            }
            why = serverrules::castRestriction(game, *library, getPlayerId(), spell, castFrom, alreadyCounted);
            if (why.isEmpty()) {
                why = serverrules::castTimingRefusal(game, *library, getPlayerId(), spell, altTiming,
                                                     request.hasX ? request.x : -1); // FLASH-TIMING
            }
        }
        if (!why.isEmpty()) {
            Event_GameLogNotice refusal;
            refusal.set_notice_type(Event_GameLogNotice::CAST_RESTRICTED);
            refusal.set_card_id(spell->getId());
            if (!spell->getFaceDown()) { // #1986: a face-down spell's name stays hidden
                refusal.set_card_name(effecthandlers::nameOf(spell).toStdString());
            }
            refusal.set_reason(why.toStdString());
            game->enqueueRefusal(refusal, playerId, nullptr, ges); // the reason says "a face-down spell" itself
            // The reason also rides the response, so a caller that reads only it (not the game log) is told why.
            auto *refused = new Response_PayCost;
            refused->set_paid(false);
            costinfo::addIssue(refused, serverProse(QStringLiteral("cast.restricted"), QStringLiteral("%1"), {why}),
                               {});
            rc.setResponseExtension(refused);
            return Response::RespContextError;
        }
    }
    const CostPayResult result = CostPayer(game, this, library).pay(spell, request, manaHistory, &ges);

    auto *re = new Response_PayCost;
    switch (result.plan.status) {
        case rules::PaymentPlan::Forced:
            re->set_status(result.costMayChange ? Response_PayCost::NEEDS_CHOICE : Response_PayCost::FORCED);
            break;
        case rules::PaymentPlan::NeedsChoice:
            re->set_status(Response_PayCost::NEEDS_CHOICE);
            break;
        case rules::PaymentPlan::Insufficient:
            re->set_status(Response_PayCost::INSUFFICIENT);
            break;
        case rules::PaymentPlan::Unsupported:
            re->set_status(Response_PayCost::UNSUPPORTED);
            break;
    }
    re->set_paid(result.outcome == CostPayResult::Paid);
    if (!result.castOption.isEmpty()) {
        re->set_cast_option(result.castOption.toStdString());
    }
    auto costText = [](const rules::Cost &cost) {
        QStringList shards;
        for (const rules::ManaShard &shard : cost.mana.shards) {
            shards << shard.text;
        }
        for (const rules::CostPart &part : cost.parts) {
            shards << part.raw;
        }
        return (shards.isEmpty() ? QStringLiteral("0") : shards.join(QLatin1Char(' '))).toStdString();
    };
    // REDUCE-COST: an unsupported plan (a Discard part, say) still shows the priced text when a change applied.
    if (result.plan.status != rules::PaymentPlan::Unsupported || !result.adjustments.isEmpty()) {
        re->set_cost(costText(result.plan.effectiveCost));
        costinfo::fillCostParts(QString::fromStdString(re->cost()), re->mutable_cost_parts(),
                                effecthandlers::nameOf(spell));
        if (!result.adjustments.isEmpty()) {
            re->set_base_cost(costText(result.baseCost));
            costinfo::fillCostParts(QString::fromStdString(re->base_cost()), re->mutable_base_cost_parts(),
                                    effecthandlers::nameOf(spell));
        }
    }
    re->set_has_x_cost(result.xCharged || costinfo::costHasX(result.baseCost) ||
                       result.plan.reasons.contains(QStringLiteral("cost:X")));
    for (const CostAdjustment &adjustment : result.adjustments) {
        auto *out = re->add_adjustments();
        out->set_card_id(adjustment.cardId);
        out->set_card_name(adjustment.cardName.toStdString());
        out->set_raise(adjustment.raise);
    }
    re->set_commander_tax(result.commanderTax);
    if (result.xCharged) {
        re->set_x_paid(result.xValue);
    }
    if (result.charged.options.testFlag(CastOption::Kicked)) {
        re->set_kicks_paid(result.repeatedCostCharged ? result.repeatedCostValue : result.kicksValue);
    }
    if (result.charged.options.testFlag(CastOption::Buyback)) {
        re->set_buyback_paid(true);
    }
    if (result.altCharged) {
        re->set_alt_cost_paid(true);
    }
    fillManaPool(re->mutable_pool(), result.pool);
    fillManaPool(re->mutable_spend(), result.spend.spend);
    re->set_life(result.spend.life);
    re->set_shortfall(result.plan.shortfall);
    re->set_needs_tap(result.plan.needsTap);
    for (const QString &reason : result.plan.reasons) {
        re->add_reasons(reason.toStdString());
    }
    const QString proseName = spell->getFaceDown() ? QString() : effecthandlers::nameOf(spell);
    for (const ServerProse &issue : result.issues) {
        costinfo::addIssue(re, issue, proseName);
    }
    if (result.outcome == CostPayResult::Refused) {
        costinfo::addIssue(re, serverProse(QStringLiteral("cast.refused"), QStringLiteral("%1"), {result.reason}),
                           proseName);
    }
    for (const ServerProse &line : result.restrictionRefusals) {
        costinfo::addRestrictionRefusal(re, line, proseName);
    }
    if (result.restrictedPool.total() > 0) {
        fillManaPool(re->mutable_restricted_pool(), result.restrictedPool);
    }
    for (const ManaSource &source : result.sources) {
        auto *out = re->add_sources();
        out->set_card_id(source.cardId);
        out->set_card_name(source.cardName.toStdString());
        out->set_ability_index(source.abilityIndex);
        if (!source.abilityKey.isEmpty()) {
            out->set_ability_key(source.abilityKey.toStdString());
        }
        out->set_produces(source.produces.toStdString());
        out->set_choose(source.choose);
        out->set_amount(source.amount);
    }
    if (result.hasAutoTap) {
        auto *planOut = re->mutable_auto_tap();
        planOut->set_feasible(result.autoTap.feasible);
        for (const rules::AutoTapStep &step : result.autoTap.steps) {
            auto *stepOut = planOut->add_steps();
            stepOut->set_card_id(step.cardId);
            stepOut->set_card_name(step.cardName.toStdString());
            stepOut->set_ability_index(step.abilityIndex);
            if (!step.abilityKey.isEmpty()) {
                stepOut->set_ability_key(step.abilityKey.toStdString());
            }
            for (const QString &pick : step.choice) {
                stepOut->add_choice(pick.toStdString());
            }
            stepOut->set_produced(step.produced.toStdString());
            stepOut->set_life_loss(step.lifeLoss);
            stepOut->set_restricted(step.restricted);
        }
        fillManaPool(planOut->mutable_spend(), result.autoTap.spend);
        planOut->set_life(result.autoTap.life);
        planOut->set_tap_life_loss(result.autoTap.tapLifeLoss);
        if (result.autoTap.excess.total() > 0) {
            fillManaPool(planOut->mutable_excess(), result.autoTap.excess);
        }
        for (const QString &warning : result.autoTap.warnings) {
            planOut->add_warnings(warning.toStdString());
        }
        planOut->set_has_manual_only_sources(result.autoTapHasManualOnly);
    }
    rc.setResponseExtension(re);

    if (result.outcome == CostPayResult::Refused) {
        if (!cmd.preview()) {
            reaskOptionalCost(spell, result, ges);
        }
        return Response::RespContextError;
    }
    if (result.outcome == CostPayResult::Paid) {
        recordPayment(spell, result, ges);
    }
    if (result.altPick.needed && !cmd.preview() && result.outcome == CostPayResult::NotPaid) {
        if (!openCostPrompt(spell, result, request, ges)) {
            costinfo::addIssue(
                re,
                serverProse(QStringLiteral("cost.question_waiting"),
                            QStringLiteral("another question is waiting for an answer; answer it, then pay again")),
                {});
        }
    }
    return Response::RespOk;
}

void Server_Player::reaskOptionalCost(Server_Card *spell, const CostPayResult &result, GameEventStorage &ges)
{
    // A second payment of a spell whose sacrifice or tap is already made changes nothing.
    if (result.optionalCostGone && !game->getPendingResolve() && spell->getBargained() <= 0 &&
        spell->getTeamwork() <= 0) {
        spell->reopenExtraCostChoice();
        openCastChoice(spell, ges);
    }
}

bool Server_Player::openCostPrompt(Server_Card *spell,
                                   const CostPayResult &result,
                                   CostPayRequest request,
                                   GameEventStorage &ges)
{
    if (game->getPendingResolve()) {
        return false;
    }
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = playerId;
    pending.responderId = result.altPick.responderId >= 0 ? result.altPick.responderId : playerId;
    pending.spec.responderId = pending.responderId;
    pending.cardId = spell->getId();
    pending.cardName = result.altPick.assistStage > 0 ? QString() : result.cardName;
    pending.spec.kind = result.altPick.players ? PromptSpec::PickMode : PromptSpec::PickCards;
    pending.spec.min = result.altPick.convoke || result.altPick.harmonize || result.altPick.anyNumber
                           ? 0
                           : (result.altPick.anyCount ? 1 : result.altPick.count); // convoke: any number, none included
    pending.spec.max = result.altPick.count;
    pending.spec.text = result.altPick.text;
    for (const CostPayResult::AltPickOption &option : result.altPick.options) {
        PromptOption o;
        o.key = QStringLiteral("%1%2").arg(result.altPick.players ? 'p' : 'c').arg(option.id);
        o.label = option.label;
        if (!result.altPick.players) {
            o.playerId = option.playerId;
            o.zoneName = option.zone;
            o.cardId = option.id;
        }
        pending.spec.options.append(o);
    }
    pending.deadline = game->promptDeadline();
    request.convokePrompt = result.altPick.convoke;
    request.harmonizePrompt = result.altPick.harmonize;
    request.assistStage = result.altPick.assistStage;
    pending.altCostRequest = std::make_shared<CostPayRequest>(request);
    game->openPrompt(pending, ges);
    return true;
}

void Server_Player::madnessToGraveyard(int cardId, GameEventStorage &ges)
{
    madnessQueue.removeAll(cardId);
    Server_CardZone *exile = zones.value(ZoneNames::EXILE);
    Server_CardZone *grave = zones.value(ZoneNames::GRAVE);
    Server_Card *card = exile ? exile->getCard(cardId) : nullptr;
    if (card && grave && card->getMadness() == Server_Card::MadnessPending) {
        CardToMove move;
        move.set_card_id(cardId);
        mutators::moveCard(this, ges, exile, {&move}, grave, 0, 0);
    }
    // MADNESS-MORE: the question is over (closePrompt has already reset it): the next waiting card is asked.
    if (!madnessHold) {
        askNextMadness(ges);
    }
}

void Server_Player::withdrawMadness(int cardId, GameEventStorage &ges)
{
    madnessHold = true;
    const PendingResolve *open = game->getPendingResolve();
    if (open && open->madness && open->cardId == cardId && open->casterId == playerId) {
        game->closePrompt(Event_PromptClosed::SUPERSEDED, QString(), ges);
    }
    madnessToGraveyard(cardId, ges);
    madnessHold = false;
}

void Server_Player::askNextMadness(GameEventStorage &ges)
{
    if (game->getPendingResolve()) {
        return;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    Server_Player *active = nullptr;
    for (Server_Player *candidate : live) {
        if (candidate->getPlayerId() == game->turn().getActivePlayer()) {
            active = candidate;
        }
    }
    const QList<Server_Player *> ordered = effectsupport::inTurnOrderFrom(game, live, active ? active : this, false);
    for (Server_Player *asked : ordered) {
        Server_CardZone *exile = asked->zones.value(ZoneNames::EXILE);
        while (!asked->madnessQueue.isEmpty()) {
            Server_Card *card = exile ? exile->getCard(asked->madnessQueue.takeFirst()) : nullptr;
            if (card && card->getMadness() == Server_Card::MadnessPending) {
                asked->openMadnessPrompt(card, ges);
                return;
            }
        }
    }
}

void Server_Player::openMadnessPrompt(Server_Card *card, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    const rules::CardFace *face = library ? serverrules::faceOf(*library, card) : nullptr;
    const rules::AltCastSpec madness =
        face ? rules::AltCastSpec::firstSupported(*face, rules::AltCastSpec::Madness) : rules::AltCastSpec();
    if (madness.kind == rules::AltCastSpec::None || conceded || game->getPendingResolve()) {
        madnessToGraveyard(card->getId(), ges);
        return;
    }
    QStringList shards;
    for (const rules::ManaShard &shard : madness.cost.mana.shards) {
        shards << shard.text;
    }
    for (const rules::CostPart &part : madness.cost.parts) {
        shards << part.raw;
    }
    const QString cost = shards.isEmpty() ? QStringLiteral("0") : shards.join(QLatin1Char(' '));
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = playerId;
    pending.responderId = playerId;
    pending.cardId = card->getId();
    pending.cardName = card->getName();
    pending.madness = true;
    pending.spec =
        twoOptionPrompt(PromptSpec::UnlessPay, playerId,
                        QStringLiteral("Cast %1 for its madness cost (%2)?").arg(card->getName(), cost),
                        QStringLiteral("pay"), QStringLiteral("decline"), QStringLiteral("Cast it for %1").arg(cost),
                        QStringLiteral("Put it into the graveyard"));
    pending.spec.min = 1;
    pending.spec.max = 1;
    pending.deadline = game->promptDeadline();
    game->openPrompt(pending, ges);
}

Response::ResponseCode
Server_Player::answerMadness(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    Server_CardZone *exile = zones.value(ZoneNames::EXILE);
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_Card *card = exile ? exile->getCard(pending.cardId) : nullptr;
    if (!card || card->getMadness() != Server_Card::MadnessPending || conceded || !stack) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card is no longer waiting in exile"), ges);
        return Response::RespContextError;
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (keys.isEmpty() || keys.first() != QLatin1String("pay")) {
        madnessToGraveyard(pending.cardId, ges); // also asks the next waiting card
        return Response::RespOk;
    }
    madnessQueue.removeAll(pending.cardId);
    // Cast it: the move onto the stack is the cast (castFromZone is exile); the caster then pays with Command_PayCost,
    // which prices the spell at its madness cost.
    CardToMove move;
    move.set_card_id(pending.cardId);
    const QString name = card->getName();
    if (mutators::moveCard(this, ges, exile, {&move}, stack, 0, 0) != Response::RespOk) {
        madnessQueue.append(pending.cardId); // never leave the card stuck in exile: it goes to the graveyard
        madnessToGraveyard(pending.cardId, ges);
        return Response::RespContextError;
    }
    Server_Card *spell = stack->getCard(pending.cardId);
    for (Server_Card *candidate : stack->getCards()) {
        if (!spell && candidate->getName() == name && candidate->getMadness() == Server_Card::MadnessNone) {
            spell = candidate;
        }
    }
    if (spell) {
        spell->setMadness(Server_Card::MadnessCast);
    }
    // SPELLCAST-ORIGINS: the move onto the stack is a cast from exile, so it sets off the same "whenever a spell is
    // cast" triggers as a cast from hand. A prompt answer offers only zone batches (offeredByAutomation), so raise
    // them here. They are ordinary offers on the stack: each one resolves or is declined on its own, and undoing its
    // resolve brings it back, as for a cast from hand.
    game->offerTriggers(ges);
    askNextMadness(ges); // MADNESS-MORE: the question is over; the next waiting card is asked
    return Response::RespOk;
}

bool Server_Player::openCrewPrompt(Server_Card *vehicle,
                                   Server_Card *token,
                                   int needed,
                                   const QList<CrewCandidate> &options,
                                   GameEventStorage &ges)
{
    if (game->getPendingResolve()) {
        return false;
    }
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = playerId;
    pending.responderId = playerId;
    pending.cardId = token->getId();
    pending.cardName = vehicle->getName();
    pending.crewNeeded = needed;
    pending.crewVehicleId = vehicle->getId();
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = needed > 0 ? 1 : 0;
    pending.spec.max = int(options.size());
    pending.spec.text = QStringLiteral("Crew %1: tap untapped creatures with total power %1 or greater").arg(needed);
    for (const CrewCandidate &candidate : options) {
        PromptOption o;
        o.key = QStringLiteral("c%1").arg(candidate.card->getId());
        o.label = QStringLiteral("%1 (power %2)").arg(candidate.card->getName()).arg(candidate.power);
        o.playerId = playerId;
        o.zoneName = ZoneNames::TABLE;
        o.cardId = candidate.card->getId();
        pending.spec.options.append(o);
    }
    pending.deadline = game->promptDeadline();
    game->openPrompt(pending, ges);
    return true;
}

Response::ResponseCode
Server_Player::answerCrewCost(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_CardZone *table = zones.value(ZoneNames::TABLE);
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_Card *token = stack ? stack->getCard(pending.cardId) : nullptr;
    Server_Card *vehicle = table ? table->getCard(pending.crewVehicleId) : nullptr;
    if (!token || !vehicle || conceded || !library || vehicle->getName() != pending.cardName) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the Vehicle is no longer on the battlefield"),
                          ges);
        return Response::RespContextError;
    }
    // Judge the answer against the board as it is now; nothing changes until it is a complete payment.
    QList<CrewCandidate> candidates;
    const QString problem = crewCandidates(this, *library, vehicle, pending.crewNeeded, candidates);
    QList<Server_Card *> crew;
    qint64 total = 0;
    QString refusal = problem;
    if (refusal.isEmpty()) {
        for (const QString &key : keys) {
            bool found = false;
            for (const CrewCandidate &candidate : candidates) {
                if (candidate.card->getId() == key.mid(1).toInt() && !crew.contains(candidate.card)) {
                    crew.append(candidate.card);
                    total += candidate.power;
                    found = true;
                }
            }
            if (!found) {
                refusal = QStringLiteral("a chosen creature can no longer crew");
            }
        }
        if (refusal.isEmpty() && total < pending.crewNeeded) {
            refusal = QStringLiteral("the chosen creatures have total power %1; crewing needs %2")
                          .arg(total)
                          .arg(pending.crewNeeded);
        }
    }
    if (!refusal.isEmpty()) {
        // The question stays open: choose again, or cancel to drop the activation. Nothing was tapped.
        const Event_GameLogNotice notice = gaplog::resolveRefusedNotice(
            vehicle->getId(), effecthandlers::nameOf(vehicle), ZoneNames::TABLE, refusal, true);
        ges.enqueueGameEvent(notice, playerId);
        return Response::RespContextError;
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    // CR 702.122a / 602.2b: tapping the crew is the cost, paid now, before the ability can be responded to.
    ManaRecord record;
    record.kind = ManaRecord::PayCost;
    record.cardId = token->getId();
    record.cardName = token->getName();
    record.crewRecorded = true;
    // Crew and Saddle share this payment, so the action is the source's: a Mount is saddled, anything else crewed
    // (the same test crewCandidates makes). One kind of event per action, never both: a card may carry a Mode$ Crewed
    // and a Mode$ Saddled line, and both must not fire from one payment.
    const bool saddling = serverrules::factsOf(*library, vehicle, true, false).types.contains(QStringLiteral("Mount"));
    QStringList names;
    for (Server_Card *member : crew) {
        mutators::setCardTapped(this, ges, member, true, true);
        if (saddling) {
            // "A creature that saddled it this turn": remembered on the creature for the turn, put back on undo.
            const int epoch = game->getTurnEpoch();
            record.saddlersBefore.append({member->getId(), member->getSaddlerEpoch(), member->getSaddledMountIds()});
            QList<int> mounts = member->getSaddlerEpoch() == epoch ? member->getSaddledMountIds() : QList<int>();
            if (!mounts.contains(vehicle->getId())) {
                mounts.append(vehicle->getId());
            }
            member->setSaddlerRecord(epoch, mounts);
        }
        record.tappedIds.append(member->getId());
        record.tappedNames.append(member->getName());
        names << member->getName();
        // P5d: each creature that crews sets off Crewed triggers (one event each), or Saddled triggers when it
        // saddled a Mount instead. The Mount or Vehicle is the event's subject (so Defined$ TriggeredCard* names
        // it); ValidCrew$ judges the creature.
        TriggerEvent action;
        action.kind = saddling ? rules::TriggerSpec::Event::Saddled : rules::TriggerSpec::Event::Crewed;
        action.subject = vehicle;
        action.subjectZoneChanges = vehicle->getZoneChanges();
        action.controllerId = playerId; // the Vehicle is on the activating player's battlefield
        serverrules::applyPublicIdentity(action, vehicle);
        action.crewCard = member;
        action.crewControllerId = playerId; // only the activating player's creatures can crew
        action.crewCount = int(crew.size());
        action.crewFacts = serverrules::factsOf(*library, member, true, false);
        action.turnPlayerId = game->turn().getActivePlayer();
        game->noteTriggerEvent(action);
    }
    // The Vehicle remembers how many crewed it, for the BecomesCrewed trigger when the crew ability resolves.
    vehicle->setPendingCrewCount(int(crew.size()));
    recordManaAction(record);
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COST_PAID);
    event.set_card_id(token->getId());
    event.set_card_name(effecthandlers::nameOf(vehicle).toStdString());
    event.set_zone_name(ZoneNames::STACK);
    event.set_value(int(total));
    event.set_reason(QStringLiteral("crewed with %1").arg(names.join(QStringLiteral(", "))).toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

void Server_Player::recordManaAction(const ManaRecord &record)
{
    manaHistory.append(record);
    manaHistory.last().serial = ++manaActionsRecorded;
    while (manaHistory.size() > MAX_MANA_HISTORY) {
        manaHistory.removeFirst();
    }
}

bool Server_Player::canUndoManaSince(int serial)
{
    if (manaHistory.isEmpty() || manaHistory.last().serial <= serial) {
        return false;
    }
    if (refusedManaUndo && refusedManaUndo->sameAs(gamestate::GameStateSnapshot::capture(game))) {
        return false;
    }
    GameEventStorage unused;
    return ManaTapper::undo(game, this, manaHistory.last(), unused, true).isEmpty();
}

bool Server_Player::hasPaymentFor(int spellId) const
{
    return std::any_of(manaHistory.cbegin(), manaHistory.cend(), [spellId](const ManaRecord &record) {
        return record.kind == ManaRecord::PayCost && record.cardId == spellId;
    });
}

/// A card's id can come back after an undo, so the payment must also be for this stay on the stack. An ability has only
/// the one, and an undo that makes its token again doesn't keep the count.
static bool isPaymentFor(const ManaRecord &record, const Server_Card *spell)
{
    return record.kind == ManaRecord::PayCost && record.cardId == spell->getId() &&
           (record.cardZoneChanges < 0 || record.cardZoneChanges == spell->getZoneChanges() ||
            spell->getDestroyOnZoneChange());
}

bool Server_Player::isPaidFor(const Server_Card *spell) const
{
    return std::any_of(manaHistory.cbegin(), manaHistory.cend(),
                       [spell](const ManaRecord &record) { return isPaymentFor(record, spell); });
}

QString Server_Player::undoNewestMana(GameEventStorage &ges)
{
    if (manaHistory.isEmpty()) {
        return QStringLiteral("there is no mana to undo");
    }
    const ManaRecord record = manaHistory.last();
    const QString problem = ManaTapper::undo(game, this, record, ges);
    if (problem.isEmpty()) {
        manaHistory.removeLast();
    }
    return problem;
}

QString Server_Player::newerManaThanPaymentsFor(const QList<Server_Card *> &spells) const
{
    if (manaHistory.isEmpty() || std::any_of(spells.cbegin(), spells.cend(), [this](const Server_Card *spell) {
            return isPaymentFor(manaHistory.last(), spell);
        })) {
        return {};
    }
    return QStringLiteral("mana was made or spent after %1 was paid for; undo that mana first")
        .arg(spells.size() == 1 && !spells.first()->getFaceDown() ? spells.first()->getName() : QStringLiteral("it"));
}

QString Server_Player::takeBackPaymentsFor(const QList<Server_Card *> &spells, bool newerToo, GameEventStorage &ges)
{
    // Looked up first: the undo of a Crew payment takes the ability off the stack.
    QSet<int> payments;
    for (const ManaRecord &record : std::as_const(manaHistory)) {
        if (std::any_of(spells.cbegin(), spells.cend(),
                        [&record](const Server_Card *spell) { return isPaymentFor(record, spell); })) {
            payments.insert(record.serial);
        }
    }
    while (!payments.isEmpty()) {
        const int serial = manaHistory.last().serial;
        const QString problem =
            newerToo || payments.contains(serial) ? undoNewestMana(ges) : QStringLiteral("other mana was spent since");
        if (!problem.isEmpty()) {
            return QStringLiteral("its payment can't be taken back: %1").arg(problem);
        }
        payments.remove(serial);
    }
    return {};
}

void Server_Player::recordPayment(Server_Card *spell, const CostPayResult &result, GameEventStorage &ges)
{
    recordManaAction(result.record);
    // What the payment set off (a `Spell.ManaSpent` / `Spell.Kicked` cast trigger) is kept with it: undoing the
    // payment withdraws the offers.
    QList<QPair<int, int>> paymentOffers;
    game->offerTriggers(ges, &paymentOffers);
    addOffersToLastMana(paymentOffers);
    QString spent = result.spend.spend.toString();
    if (result.spend.life > 0) {
        spent += QStringLiteral(", %1 life").arg(result.spend.life);
    }
    if (!result.issues.isEmpty()) {
        spent += QStringLiteral("; ") + texts(result.issues).join(QStringLiteral("; "));
    }
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COST_PAID);
    event.set_card_id(spell->getId());
    event.set_card_name(result.cardName.toStdString());
    event.set_zone_name(ZoneNames::STACK);
    event.set_value(result.spend.spend.total());
    event.set_reason(spent.toStdString());
    ges.enqueueGameEvent(event, playerId);
    if (result.altCharged) {
        // ALT-COST-ADVERTISE: say in the log that the spell was cast for its alternative cost, not its mana cost.
        Event_GameLogNotice alt;
        alt.set_notice_type(Event_GameLogNotice::ALT_COST_PAID);
        alt.set_card_id(spell->getId());
        alt.set_card_name(result.cardName.toStdString());
        alt.set_zone_name(ZoneNames::STACK);
        alt.set_reason(result.altCostText.left(MAX_TEXT_LENGTH).toStdString());
        ges.enqueueGameEvent(alt, playerId);
    }
    askNextMadness(ges); // B6: a card with madness discarded to pay the cost waits in exile for its owner's answer
}

Response::ResponseCode
Server_Player::answerAltCostPay(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    if (pending.casterId != playerId) {
        // KW-ASSIST: the helper answered; the spell and the payment are the caster's.
        auto *caster = qobject_cast<Server_Player *>(game->getPlayer(pending.casterId));
        return caster ? caster->answerAltCostPay(pending, keys, ges) : Response::RespContextError;
    }
    Server_CardZone *stack = zones.value(ZoneNames::STACK);
    Server_Card *spell = stack ? stack->getCard(pending.cardId) : nullptr;
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!spell || conceded || !library || !pending.altCostRequest) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the spell is no longer on the stack"), ges);
        return Response::RespContextError;
    }
    CostPayRequest request = *pending.altCostRequest;
    if (request.assistStage == 1) {
        // KW-ASSIST: the caster named a player (or none); a named one is asked how much they pay next.
        request.assistStage = 0;
        if (keys.isEmpty()) {
            request.assistAnswered = true;
            request.assistAmount = 0;
        } else {
            request.assistPayerId = keys.first().mid(1).toInt();
        }
    } else if (request.assistStage == 2) {
        request.assistStage = 0;
        request.assistAnswered = true;
        request.assistAmount = keys.isEmpty() ? 0 : keys.first().mid(1).toInt();
    } else if (request.harmonizePrompt) {
        // KW-HARMONIZE: the creature to tap for the reduction, or none. Convoke is asked for by itself afterwards.
        request.harmonizePrompt = false;
        request.harmonizeAnswered = true;
        request.harmonizePick = keys.isEmpty() ? -1 : keys.first().mid(1).toInt();
    } else if (request.convokePrompt) {
        // KW-CONVOKE: the answer is the creatures to tap (none is fine); the alternative-cost picks, if any, stay.
        request.convokePrompt = false;
        request.convokeAnswered = true;
        request.convokePicks.clear();
        for (const QString &key : keys) {
            request.convokePicks.append(key.mid(1).toInt());
        }
    } else {
        request.hasAltPicks = true;
        request.altPicks.clear();
        for (const QString &key : keys) {
            request.altPicks.append(key.mid(1).toInt());
        }
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    const CostPayResult result = CostPayer(game, this, library).pay(spell, request, manaHistory, &ges);
    if (result.outcome == CostPayResult::Paid) {
        recordPayment(spell, result, ges);
        return Response::RespOk;
    }
    if (result.outcome == CostPayResult::NotPaid && result.altPick.needed &&
        openCostPrompt(spell, result, request, ges)) {
        return Response::RespOk; // the next question of the same payment (an alternative-cost pick, then the convoke
                                 // creatures)
    }
    const QString notPaid =
        result.outcome == CostPayResult::Refused ? result.reason : texts(result.issues).join(QStringLiteral("; "));
    const Event_GameLogNotice notice =
        gaplog::resolveRefusedNotice(spell->getId(), result.cardName, ZoneNames::STACK,
                                     QStringLiteral("the alternative cost was not paid: %1").arg(notPaid), true);
    game->enqueueRefusal(notice, playerId, spell, ges);
    reaskOptionalCost(spell, result, ges);
    return Response::RespContextError;
}

Response::ResponseCode
Server_Player::cmdDeclareAttacker(const Command_DeclareAttacker &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    QString cardName;
    const QString reason = combat::declareAttacker(game, this, *library, cmd, ges, cardName);
    if (reason.isEmpty()) {
        return Response::RespOk;
    }
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
    event.set_card_name(cardName.toStdString());
    event.set_reason(reason.toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespContextError;
}

Response::ResponseCode
Server_Player::cmdDeclareBlocker(const Command_DeclareBlocker &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    QString cardName;
    const QString reason = combat::declareBlocker(game, this, *library, cmd, ges, cardName);
    if (reason.isEmpty()) {
        return Response::RespOk;
    }
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
    event.set_card_name(cardName.toStdString());
    event.set_reason(reason.toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespContextError;
}

Response::ResponseCode
Server_Player::cmdConfirmCombat(const Command_ConfirmCombat &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    const QString reason = combat::confirmCombat(game, this, *library, cmd, ges);
    if (reason.isEmpty()) {
        return Response::RespOk;
    }
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
    event.set_reason(reason.toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespContextError;
}

Response::ResponseCode
Server_Player::cmdDealCombatDamage(const Command_DealCombatDamage &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    CombatResolver resolver(game, *library);
    if (cmd.preview()) {
        auto *plan = new Response_CombatDamagePlan;
        resolver.plan(cmd, *plan);
        rc.setResponseExtension(plan);
        return Response::RespOk;
    }
    // G14: the choice that deal opened is still waiting; asking again changes nothing and is no refusal.
    if (const PendingResolve *open = game->getPendingResolve(); open && open->paused && open->paused->combatDeal) {
        return Response::RespOk;
    }
    QString reason;
    QString summary;
    if (game->turn().getActivePlayer() != playerId && !isJudge()) {
        reason = QStringLiteral("only the active player or a judge deals combat damage");
    } else {
        reason = resolver.deal(this, cmd, ges, summary);
    }
    Event_GameLogNotice event;
    if (!reason.isEmpty()) {
        event.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
        event.set_reason(reason.toStdString());
        ges.enqueueGameEvent(event, playerId);
        return Response::RespContextError;
    }
    event.set_notice_type(Event_GameLogNotice::COMBAT_DAMAGE_DEALT);
    event.set_value(game->getCombat().getDamageStep());
    event.set_reason(summary.toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

void Server_Player::getPlayerProperties(ServerInfo_PlayerProperties &result)
{
    Server_AbstractPlayer::getPlayerProperties(result);
    // Monarch, the initiative and completed dungeons are ordinary Magic state (CR 724, 725, 309.7), not
    // Commander-only: a non-Commander game shows the right holder too.
    result.set_monarch(game->getDesignationHolder(Command_SetDesignation::MONARCH) == playerId);
    result.set_initiative(game->getDesignationHolder(Command_SetDesignation::INITIATIVE) == playerId);
    result.set_dungeons_completed_count(static_cast<unsigned int>(completedDungeons.size()));
    for (const QString &name : completedDungeons) {
        result.add_completed_dungeons(name.toStdString());
    }
    if (game->getCommanderRules() || game->getAutomateCardEffects()) {
        result.set_citys_blessing(game->hasCitysBlessing(playerId));
    }
    serverrules::fillPlayState(game, playerId, result);
}

Response::ResponseCode Server_Player::cmdChangeZoneProperties(const Command_ChangeZoneProperties &cmd,
                                                              ResponseContainer &rc,
                                                              GameEventStorage &ges)
{
    auto ret = Server_AbstractPlayer::cmdChangeZoneProperties(cmd, rc, ges);
    if (ret != Response::RespOk) {
        return ret; // a refused change reveals nothing either
    }

    Server_CardZone *zone = zones.value(nameFromStdString(cmd.zone_name()));
    if (!zone) {
        return Response::RespNameNotFound;
    }

    revealTopCardIfNeeded(zone, ges);
    return ret;
}

Response::ResponseCode
Server_Player::cmdReverseTurn(const Command_ReverseTurn &cmd, ResponseContainer &rc, GameEventStorage &ges)
{

    if (!isJudge() && conceded) {
        return Response::RespContextError;
    }
    return Server_AbstractParticipant::cmdReverseTurn(cmd, rc, ges);
}

Response::ResponseCode
Server_Player::cmdSetPlaymat(const Command_SetPlaymat &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    Q_UNUSED(rc);

    if (!deck) {
        return Response::RespContextError;
    }

    const auto &pp = cmd.playmat_params();
    const auto rawName = QString::fromStdString(pp.card_name());
    const auto rawProviderId = QString::fromStdString(pp.card_provider_id());
    if (rawName.length() > MAX_NAME_LENGTH || rawProviderId.length() > MAX_NAME_LENGTH) {
        return Response::RespInvalidData;
    }
    // Card art rules apply to playmats as well: reject DENY-listed art, like
    // cmdSetCardArtParams does. Empty clears the playmat and is always allowed.
    if (!rawName.isEmpty()) {
        auto *db = game->getRoom()->getServer()->getDatabaseInterface();
        if (db && !db->isCardArtAllowed(rawName, rawProviderId)) {
            return Response::RespFunctionNotAllowed;
        }
    }
    PlaymatInfo playmat;
    playmat.card.name = rawName;
    playmat.card.providerId = rawProviderId;
    playmat.params.marginPctL = qBound(0.0, pp.margin_pct_l(), 0.95);
    playmat.params.marginPctR = qBound(0.0, pp.margin_pct_r(), 0.95);
    playmat.params.verticalOffset = qBound(0.0, pp.vertical_offset(), 1.0);
    playmat.params.zoom = qBound(0.1, pp.zoom(), 4.0);
    deck->setPlaymat(playmat);

    Event_PlayerPropertiesChanged event;
    auto *props = event.mutable_player_properties();
    props->set_sideboard_locked(sideboardLocked);
    props->set_deck_hash(deck->getDeckHash().toStdString());
    auto *playmatParams = props->mutable_playmat_params();
    playmatParams->set_card_name(playmat.card.name.toStdString());
    playmatParams->set_card_provider_id(playmat.card.providerId.toStdString());
    playmatParams->set_margin_pct_l(playmat.params.marginPctL);
    playmatParams->set_margin_pct_r(playmat.params.marginPctR);
    playmatParams->set_vertical_offset(playmat.params.verticalOffset);
    playmatParams->set_zoom(playmat.params.zoom);
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

void Server_Player::getInfo(ServerInfo_Player *info,
                            Server_AbstractParticipant *recipient,
                            bool omniscient,
                            bool withUserInfo)
{
    Server_AbstractPlayer::getInfo(info, recipient, omniscient, withUserInfo);

    for (Server_Counter *counter : counters) {
        counter->getInfo(info->add_counter_list());
    }
}

void Server_Player::addCompletedDungeon(const QString &name)
{
    if (!name.isEmpty()) {
        completedDungeons.append(name);
    }
}

void Server_Player::popCompletedDungeon(const QString &name)
{
    for (int i = int(completedDungeons.size()) - 1; i >= 0; --i) {
        if (completedDungeons.at(i) == name) {
            completedDungeons.removeAt(i);
            return;
        }
    }
}
