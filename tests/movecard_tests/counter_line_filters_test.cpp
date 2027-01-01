/** @file counter_line_filters_test.cpp
 *  @brief #4372: a counter replacement line only touches the placements its own filters name: the affected card and its
 *         zone, the player, the counter type, who puts the counters and what makes them. A line the server can't apply
 *         refuses those placements with a notice and leaves every other one alone. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"cub", "Name:Test Cub\nManaCost:2\nTypes:Creature Bear\nPT:0/0\nK:etbCounter:P1P1:2\n"},
    {"urn", "Name:Test Urn\nManaCost:2\nTypes:Artifact\nK:etbCounter:CHARGE:3\n"},
    {"hitter", "Name:Test Hitter\nManaCost:2 B\nTypes:Creature Human\nPT:2/2\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidLKI$ "
               "Creature.OppCtrl | ReplaceWith$ Exile\n"
               "SVar:Exile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile | "
               "RememberChanged$ True | SubAbility$ DBPutCounter\n"
               "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ HIT | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Vorinclex, Monstrous Raider's lines: both are about permanents and players.
    {"raider", "Name:Test Raider\nManaCost:4 G G\nTypes:Creature Praetor\nPT:6/6\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
               "Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters | Description$ x\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | ValidObject$ "
               "Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters | Description$ x\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ ReplaceCount$CounterNum/Twice\n"
               "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ "
               "ReplaceCount$CounterNum/HalfDown\n"},
    // Zabaz, the Glimmerwasp's line: only a modular ability's counters.
    {"wasp", "Name:Test Wasp\nManaCost:1\nTypes:Artifact Creature Insect\nPT:1/1\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCause$ Triggered.Modular | ValidCard$ "
             "Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounter | "
             "Description$ x\n"
             "SVar:AddOneMoreCounter:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
             "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    // Melira, the Living Cure's line: only poison counters its controller gets.
    {"cure", "Name:Test Cure\nManaCost:G W\nTypes:Creature Human\nPT:3/3\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ POISON | "
             "ReplaceWith$ OnlyOnePoison | Description$ only one\n"
             "SVar:OnlyOnePoison:DB$ ReplaceCounter | ValidCounterType$ POISON | Amount$ 1 | "
             "SubAbility$ DBImmediateTrigger\n"
             "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Static$ True | Execute$ TrigEffect | "
             "AfterReplacement$ True\n"
             "SVar:TrigEffect:DB$ Effect | StaticAbilities$ NoMorePoison\n"
             "SVar:NoMorePoison:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ POISON\n"},
    // A line whose body the server can't apply, about its controller's creatures and +1/+1 counters.
    {"weird", "Name:Test Weird\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
              "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
              "ValidCounterType$ P1P1 | ReplaceWith$ Weird | Description$ odd\nSVar:Weird:DB$ Draw | NumCards$ 1\n"},
    // Unreadable bodies on enchantments, so a resolving effect can bring the line onto the battlefield.
    {"odd_charm", "Name:Test Odd Charm\nManaCost:G\nTypes:Enchantment\n"
                  "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
                  "ReplaceWith$ Weird | Description$ odd\nSVar:Weird:DB$ Draw | NumCards$ 1\n"},
    {"spark_charm", "Name:Test Spark Charm\nManaCost:G\nTypes:Enchantment\n"
                    "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCause$ Triggered | ValidCard$ "
                    "Permanent.YouCtrl+inZoneBattlefield | ReplaceWith$ Weird | Description$ odd\n"
                    "SVar:Weird:DB$ Draw | NumCards$ 1\n"},
    {"recall",
     "Name:Test Recall\nManaCost:G\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Enchantment.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
     "SubAbility$ DBCounters\n"
     "SVar:DBCounters:DB$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"wake", "Name:Test Wake\nManaCost:G\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Land | Types$ Creature | Power$ 1 | Toughness$ 1 | SubAbility$ DBCounter\n"
             "SVar:DBCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"grove", "Name:Test Grove\nManaCost:no cost\nTypes:Land\n"},
    {"porter",
     "Name:Test Porter\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Recall | "
     "TriggerDescription$ x\n"
     "SVar:Recall:DB$ ChangeZoneAll | ChangeType$ Enchantment.YouOwn | Origin$ Graveyard | "
     "Destination$ Battlefield | SubAbility$ DBMove\n"
     "SVar:DBMove:DB$ MoveCounter | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | CounterNum$ All\n"},
    {"walker",
     "Name:Test Walker\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Recall | "
     "TriggerDescription$ x\n"
     "SVar:Recall:DB$ ChangeZoneAll | ChangeType$ Enchantment.YouOwn | Origin$ Graveyard | "
     "Destination$ Battlefield | SubAbility$ DBTravel\n"
     "SVar:DBTravel:DB$ TimeTravel\n"},
    {"mimic", "Name:Test Mimic\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Recall | "
              "TriggerDescription$ x\n"
              "SVar:Recall:DB$ ChangeZoneAll | ChangeType$ Enchantment.YouOwn | Origin$ Graveyard | "
              "Destination$ Battlefield | SubAbility$ DBNext\n"
              "SVar:DBNext:DB$ MultiplyCounter | Defined$ Self\n"},
    {"herald",
     "Name:Test Herald\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Recall | "
     "TriggerDescription$ x\n"
     "SVar:Recall:DB$ ChangeZoneAll | ChangeType$ Enchantment.YouOwn | Origin$ Graveyard | "
     "Destination$ Battlefield | SubAbility$ DBNext\n"
     "SVar:DBNext:DB$ Proliferate\n"},
    {"backup", "Name:Test Backup\nManaCost:2\nTypes:Creature Bird\nPT:1/1\nK:Backup:1:BackupAbility\n"
               "SVar:BackupAbility:DB$ Animate | Keywords$ Flying\n"},
    {"grow", "Name:Test Grow\nManaCost:G\nTypes:Instant\n"
             "A:SP$ PutCounter | ValidTgts$ Permanent | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"charge", "Name:Test Charge\nManaCost:G\nTypes:Instant\n"
               "A:SP$ PutCounter | ValidTgts$ Permanent | CounterType$ CHARGE | CounterNum$ 1\n"},
    {"rise", "Name:Test Rise\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
             "WithCountersType$ P1P1\n"},
    {"rise_kinds", "Name:Test Rise Kinds\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
                   "WithCountersType$ CHARGE,FINALITY\n"},
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Permanent.YouOwn | "
              "WithCountersType$ CHARGE,FINALITY\n"},
    {"raise_strong", "Name:Test Raise Strong\nManaCost:B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Permanent.YouOwn | "
                     "WithCountersType$ CHARGE,P1P1\n"},
    {"venom", "Name:Test Venom\nManaCost:B\nTypes:Sorcery\nA:SP$ Poison | ValidTgts$ Player | Num$ 2\n"},
    {"trainer",
     "Name:Test Trainer\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Train | "
     "TriggerDescription$ x\nSVar:Train:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"recomb", "Name:Test Recombiner\nManaCost:3\nTypes:Artifact Creature Construct\nPT:0/0\nK:Modular:3\n"},
    // Real cards.
    {"scales", "Name:Hardened Scales\n"
               "ManaCost:G\n"
               "Types:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ If one or more +1/+1 counters "
               "would be put on a creature you control, that many plus one +1/+1 counters are put on it instead.\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"season",
     "Name:Doubling Season\n"
     "ManaCost:4 G\n"
     "Types:Enchantment\n"
     "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ DoubleToken | "
     "EffectOnly$ True | Description$ If an effect would create one or more tokens under your control, it creates "
     "twice that many of those tokens instead.\n"
     "SVar:DoubleToken:DB$ ReplaceToken | Type$ Amount\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | EffectOnly$ "
     "True | ReplaceWith$ DoubleCounters | Description$ If an effect would put one or more counters on a permanent you "
     "control, it puts twice that many of those counters on that permanent instead.\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
     "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"zabaz", "Name:Zabaz, the Glimmerwasp\n"
              "ManaCost:1\n"
              "Types:Legendary Artifact Creature Insect\n"
              "PT:0/0\n"
              "K:Modular:1\n"
              "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCause$ Triggered.Modular | ValidCard$ "
              "Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounter | "
              "Description$ If a modular triggered ability would put one or more +1/+1 counters on a creature you "
              "control, that many plus one +1/+1 counters are put on it instead.\n"
              "SVar:AddOneMoreCounter:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
              "SVar:X:ReplaceCount$CounterNum/Plus.1\n"
              "A:AB$ Destroy | Cost$ R | ValidTgts$ Artifact.YouCtrl | TgtPrompt$ Choose target artifact you control | "
              "SpellDescription$ Destroy target artifact you control.\n"
              "A:AB$ Pump | Cost$ W | KW$ Flying | Defined$ Self | SpellDescription$ CARDNAME gains flying until end "
              "of turn.\n"},
    {"apprentice", "Name:Iron Apprentice\n"
                   "ManaCost:1\n"
                   "Types:Artifact Creature Construct\n"
                   "PT:0/0\n"
                   "K:etbCounter:P1P1:1\n"
                   "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                   "Card.Self+HasCounters | Execute$ TrigPutCounter | TriggerDescription$ When CARDNAME dies, if it "
                   "had counters on it, put those counters on target creature you control.\n"
                   "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target "
                   "creature you control | CounterType$ EachFromSource | EachFromSource$ TriggeredCardLKICopy\n"},
    {"worker", "Name:Arcbound Worker\n"
               "ManaCost:1\n"
               "Types:Artifact Creature Construct\n"
               "PT:0/0\n"
               "K:Modular:1\n"},
    {"radstorm", "Name:Radstorm\n"
                 "ManaCost:3 U\n"
                 "Types:Instant\n"
                 "K:Storm\n"
                 "A:SP$ Proliferate | SpellDescription$ Proliferate. (Choose any number of permanents and/or players, "
                 "then give each another counter of each kind already there.)\n"},
    {"faith",
     "Name:Test of Faith\n"
     "ManaCost:1 W\n"
     "Types:Instant\n"
     "A:SP$ PreventDamage | ValidTgts$ Creature | Amount$ 3 | PreventionSubAbility$ FaithsReward | ShieldEffectTarget$ "
     "Targeted | SpellDescription$ Prevent the next 3 damage that would be dealt to target creature this turn. For "
     "each 1 damage prevented this way, put a +1/+1 counter on that creature.\n"
     "SVar:FaithsReward:DB$ PutCounter | Defined$ ShieldEffectTarget | CounterType$ P1P1 | CounterNum$ PreventedDamage "
     "| SpellDescription$ Put a +1/+1 counter on this creature for each 1 damage prevented this way.\n"},
    {"hydra",
     "Name:Hooded Hydra\n"
     "ManaCost:X G G\n"
     "Types:Creature Snake Hydra\n"
     "PT:0/0\n"
     "K:etbCounter:P1P1:X\n"
     "SVar:X:Count$xPaid\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigToken | "
     "TriggerDescription$ When CARDNAME dies, create a 1/1 green Snake creature token for each +1/+1 counter on it.\n"
     "SVar:TrigToken:DB$ Token | TokenAmount$ Y | TokenScript$ g_1_1_snake | TokenOwner$ TriggeredCardController\n"
     "SVar:Y:TriggeredCard$CardCounters.P1P1\n"
     "K:Morph:3 G G\n"
     "R:Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ AddCounters | ActiveZones$ Battlefield | Description$ "
     "As CARDNAME is turned face up, put five +1/+1 counters on it.\n"
     "SVar:AddCounters:DB$ PutCounter | Defined$ Self | CounterNum$ 5 | CounterType$ P1P1\n"},
    {"vorel", "Name:Test Double Each\nManaCost:G U\nTypes:Sorcery\n"
              "A:SP$ MultiplyCounter | ValidTgts$ Artifact,Creature,Land\n"}, // Vorel of the Hull Clade's ability
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            deck.addCard(QString::fromLatin1(script[1]).section('\n', 0, 0).mid(5), "main");
        }
    }
    deck.addCard("Test Mystery", "main"); // no script: what it is isn't known
    return deck.writeToString_Native().toStdString();
}

class CounterLineFiltersTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &gec = item->getGameEvent();
            if (gec.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(gec.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        const Server_CardZone *z = zone(player, zoneName);
        if (!z) {
            return nullptr;
        }
        for (Server_Card *card : z->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    ResponseContainer commandRc{0};

    Response::ResponseCode answerPrompt(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    /// Hand to battlefield with a client's Command_MoveCard; the events stay in @ref last.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        last = std::make_unique<GameEventStorage>();
        EXPECT_EQ(player->processGameCommand(command, commandRc, *last), Response::RespOk);
        return find(player, ZoneNames::TABLE, name);
    }

    static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = qobject_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(qobject_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// @p player's spell @p name aimed at @p target and resolved; returns the notice (empty when automated).
    QString cast(Server_Player *player, const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        EXPECT_EQ(aim(player, spell, target), Response::RespOk);
        GameEventStorage ges;
        (void)resolve(player, spell, ges);
        return noticeText(ges);
    }

    /// @p player's Radstorm resolved with everything picked; false when it is refused.
    bool proliferateAll(Server_Player *player)
    {
        GameEventStorage ges;
        if (resolve(player, put(player, "Radstorm", ZoneNames::STACK), ges) != Response::RespOk) {
            return false;
        }
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return false;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                const auto &prompt = item->getGameEvent().GetExtension(Event_PromptRequest::ext).prompt();
                for (int i = 0; i < prompt.options_size(); ++i) {
                    cmd->add_option(static_cast<unsigned>(i));
                }
            }
        }
        return send(player, command) == Response::RespOk;
    }

    /// @p name enters for players[0], dies, and its trigger resolves aimed at @p target; returns the notice.
    QString diesOnto(const QString &name, Server_Card *target)
    {
        Server_Card *card = enter(players[0], name);
        EXPECT_EQ(countersOf(card, "P1P1"), 1);
        EXPECT_EQ(moveCmd(players[0], card, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
        Server_Card *offer = offerOn(players[0]);
        if (!offer) {
            ADD_FAILURE() << "no trigger";
            return {};
        }
        EXPECT_EQ(aim(players[0], offer, target), Response::RespOk);
        GameEventStorage ges;
        (void)resolve(players[0], offer, ges);
        return noticeText(ges);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static int poisonOf(const Server_Player *player)
    {
        const Server_Counter *poison = player->getCounters().value(player->getPoisonCounterId(), nullptr);
        return poison ? poison->getCount() : 0;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    std::unique_ptr<GameEventStorage> last;
};

// #4262: the raider's lines are about permanents and players; the exiled card is neither.
TEST_F(CounterLineFiltersTest, ALineAboutPermanentsLeavesACounterOnAnExiledCardAlone)
{
    startGame();
    put(players[0], "Test Hitter");
    put(players[2], "Test Raider"); // an opponent of the player who puts the hit counter: it would halve one to none
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(moveCmd(players[1], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(find(players[1], ZoneNames::EXILE, "Test Bear"), bear);
    EXPECT_EQ(countersOf(bear, "HIT"), 1);
}

TEST_F(CounterLineFiltersTest, TheSameLineStillReadsPermanents)
{
    startGame();
    put(players[0], "Test Raider");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 4); // its controller puts them: doubled
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 1); // an opponent does: halved
}

// #4276: a permanent entering with counters is no modular trigger.
TEST_F(CounterLineFiltersTest, ALineAboutModularTriggersLeavesOtherCountersAlone)
{
    startGame();
    put(players[0], "Test Wasp");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 2);
    EXPECT_EQ(countersOf(enter(players[0], "Test Urn"), "CHARGE"), 3);
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 2);
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_EQ(cast(players[0], "Test Grow", bear), QString());
    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
}

TEST_F(CounterLineFiltersTest, AnotherTriggersCountersAreNotModular)
{
    startGame();
    put(players[0], "Test Wasp");
    Server_Card *trainer = enter(players[0], "Test Trainer");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(trainer, "P1P1"), 1);
}

TEST_F(CounterLineFiltersTest, AModularTriggersCountersAreLeftToThePlayersWithANotice)
{
    startGame();
    put(players[0], "Test Wasp");
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *recombiner = enter(players[0], "Test Recombiner");
    ASSERT_EQ(countersOf(recombiner, "P1P1"), 3);
    ASSERT_EQ(moveCmd(players[0], recombiner, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(aim(players[0], offer, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("Test Wasp"))) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(golem, "P1P1"), 0);
}

TEST_F(CounterLineFiltersTest, ALineAboutPoisonYouGetLeavesEverythingElseAlone)
{
    startGame();
    put(players[0], "Test Cure");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 2);
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 2);
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_EQ(cast(players[0], "Test Grow", bear), QString());
    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    EXPECT_EQ(cast(players[0], "Test Venom", players[1]), QString());
    EXPECT_EQ(poisonOf(players[1]), 2);
}

TEST_F(CounterLineFiltersTest, ALineAboutPoisonYouGetStillStopsThatPoison)
{
    startGame();
    put(players[0], "Test Cure");
    EXPECT_TRUE(cast(players[1], "Test Venom", players[0]).contains(QStringLiteral("Test Cure")));
    EXPECT_EQ(poisonOf(players[0]), 0);
}

TEST_F(CounterLineFiltersTest, AnUnreadableBodyRefusesOnlyTheCountersItsFiltersName)
{
    startGame();
    put(players[0], "Test Weird");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *urn = put(players[0], "Test Urn");
    const int charged = countersOf(urn, "CHARGE");
    EXPECT_TRUE(cast(players[0], "Test Grow", bear).contains(QStringLiteral("Test Weird")));
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
    EXPECT_EQ(cast(players[0], "Test Grow", theirs), QString()); // another player's creature
    EXPECT_EQ(countersOf(theirs, "P1P1"), 1);
    EXPECT_EQ(cast(players[0], "Test Charge", bear), QString()); // another counter type
    EXPECT_EQ(countersOf(bear, "CHARGE"), 1);
    EXPECT_EQ(cast(players[0], "Test Grow", urn), QString()); // not a creature
    EXPECT_EQ(countersOf(urn, "P1P1"), 1);
    EXPECT_EQ(countersOf(urn, "CHARGE"), charged);
}

TEST_F(CounterLineFiltersTest, EnterCountersLeftToThePlayersComeWithANotice)
{
    startGame();
    put(players[0], "Test Weird");
    EXPECT_EQ(countersOf(enter(players[0], "Test Cub"), "P1P1"), 0);
    EXPECT_TRUE(noticeText(*last).contains(QStringLiteral("Test Weird"))) << noticeText(*last).toStdString();
    EXPECT_EQ(countersOf(enter(players[1], "Test Cub"), "P1P1"), 2);
}

// Whether Hardened Scales is about a card the server knows nothing of can only be asked once the card is there: its
// counters are left to the players with a notice, not put as if the line weren't there.
TEST_F(CounterLineFiltersTest, AMassReturnLeavesCountersALineMayBeAboutToThePlayers)
{
    startGame();
    put(players[0], "Hardened Scales");
    put(players[0], "Test Mystery", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    game->clearEntered(); // Hardened Scales was there before
    Server_Card *spell = put(players[0], "Test Rise", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(find(players[0], ZoneNames::TABLE, "Test Bear"), "P1P1"), 2);
    EXPECT_EQ(countersOf(find(players[0], ZoneNames::TABLE, "Test Mystery"), "P1P1"), 0);
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("Hardened Scales"))) << noticeText(ges).toStdString();
}

// Each kind of a list is asked about on its own: a line about +1/+1 counters leaves the others alone.
TEST_F(CounterLineFiltersTest, AListOfKindsIsAskedAboutKindByKind)
{
    startGame();
    put(players[0], "Test Weird");
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    game->clearEntered();
    Server_Card *spell = put(players[0], "Test Rise Kinds", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const Server_Card *bear = find(players[0], ZoneNames::TABLE, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(countersOf(bear, "CHARGE"), 1);
    EXPECT_EQ(countersOf(bear, "FINALITY"), 1);

    Server_Card *buried = put(players[0], "Test Golem", ZoneNames::GRAVE);
    EXPECT_TRUE(cast(players[0], "Test Raise Strong", buried).contains(QStringLiteral("Test Weird")));
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, "Test Golem"), nullptr);
    EXPECT_FALSE(cast(players[0], "Test Raise", buried).contains(QStringLiteral("Test Weird")));
    const Server_Card *golem = find(players[0], ZoneNames::TABLE, "Test Golem");
    ASSERT_NE(golem, nullptr);
    EXPECT_EQ(countersOf(golem, "CHARGE"), 1);
}

// A coloured counter (ids 0 to 5) has no name, so it is certainly not a +1/+1 counter.
TEST_F(CounterLineFiltersTest, AnUnnamedCounterIsNotTheKindALineNames)
{
    startGame();
    put(players[0], "Hardened Scales");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounter(0, 2));
    ASSERT_TRUE(bear->setCounterByType("P1P1", 1));
    EXPECT_TRUE(proliferateAll(players[0]));
    EXPECT_EQ(bear->getCounter(0), 3);
    EXPECT_EQ(countersOf(bear, "P1P1"), 3); // one more, plus one
    EXPECT_EQ(cast(players[0], "Test Double Each", bear), QString());
    EXPECT_EQ(bear->getCounter(0), 6);
    EXPECT_EQ(countersOf(bear, "P1P1"), 7); // three more, plus one
}

TEST_F(CounterLineFiltersTest, ALineAboutEveryKindReadsAnUnnamedCounter)
{
    startGame();
    put(players[0], "Doubling Season");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounter(0, 2));
    EXPECT_TRUE(proliferateAll(players[0]));
    EXPECT_EQ(bear->getCounter(0), 4);
}

// The card is gone when its trigger resolves; the trigger itself says whether it is modular.
TEST_F(CounterLineFiltersTest, ADiesTriggerThatIsNotModularIsLeftAlone)
{
    startGame();
    put(players[0], "Zabaz, the Glimmerwasp");
    Server_Card *golem = put(players[0], "Test Golem");
    EXPECT_EQ(diesOnto("Iron Apprentice", golem), QString());
    EXPECT_EQ(countersOf(golem, "P1P1"), 1);
    EXPECT_TRUE(diesOnto("Arcbound Worker", golem).contains(QStringLiteral("Zabaz")));
    EXPECT_EQ(countersOf(golem, "P1P1"), 1);
}

TEST_F(CounterLineFiltersTest, CountersForPreventedDamageAreLeftToThePlayersWithANotice)
{
    for (const bool blocked : {false, true}) {
        SCOPED_TRACE(blocked);
        startGame();
        if (blocked) {
            put(players[0], "Test Weird");
        }
        Server_Card *bear = put(players[0], "Test Bear");
        EXPECT_EQ(cast(players[0], "Test of Faith", bear), QString());
        EXPECT_EQ(cast(players[1], "Test Zap", bear).contains(QStringLiteral("Test Weird")), blocked);
        EXPECT_EQ(bear->getDamage(), 0);
        EXPECT_EQ(countersOf(bear, "P1P1"), blocked ? 0 : 2);
        delete game;
        game = nullptr;
    }
}

TEST_F(CounterLineFiltersTest, CountersForTurningFaceUpAreLeftToThePlayersWithANotice)
{
    for (const bool blocked : {false, true}) {
        SCOPED_TRACE(blocked);
        startGame();
        if (blocked) {
            put(players[0], "Test Weird");
        }
        Server_Card *hydra = put(players[0], "Hooded Hydra", ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(hydra->getId());
        move.set_face_down(true);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        ASSERT_TRUE(hydra->getFaceDown());
        Command_FlipCard flip;
        flip.set_zone(ZoneNames::TABLE);
        flip.set_card_id(hydra->getId());
        flip.set_face_down(false);
        ResponseContainer rc(0);
        GameEventStorage up;
        ASSERT_EQ(players[0]->cmdFlipCard(flip, rc, up), Response::RespOk); // it can always be turned up
        EXPECT_FALSE(hydra->getFaceDown());
        EXPECT_EQ(countersOf(hydra, "P1P1"), blocked ? 0 : 5);
        EXPECT_EQ(noticeText(up).contains(QStringLiteral("Test Weird")), blocked);
        EXPECT_EQ(players[0]->getLastFlipCounters().size(), blocked ? 0 : 1); // what an undo takes off again
        delete game;
        game = nullptr;
    }
}

} // namespace

// A line the same resolve brings onto the battlefield is asked again when the counters are put.
TEST_F(CounterLineFiltersTest, ALineThatArrivesDuringTheResolveLeavesTheCountersToThePlayers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Odd Charm", ZoneNames::GRAVE);
    GameEventStorage ges;
    (void)resolve(players[0], put(players[0], "Test Recall", ZoneNames::STACK), ges);
    EXPECT_NE(find(players[0], ZoneNames::TABLE, "Test Odd Charm"), nullptr);
    EXPECT_NE(noticeText(ges), QString());
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
}

TEST_F(CounterLineFiltersTest, ALineThatStartsMatchingDuringTheResolveLeavesTheCountersToThePlayers)
{
    startGame();
    put(players[0], "Test Odd Charm");
    Server_Card *grove = put(players[0], "Test Grove");
    const QString notice = cast(players[0], "Test Wake", grove);
    EXPECT_NE(notice, QString());
    EXPECT_EQ(countersOf(grove, "P1P1"), 0);
}

// The execute-time check is told which ability puts the counters: here a trigger, moving them.
TEST_F(CounterLineFiltersTest, ALineAboutTriggersStopsACounterMoveByATrigger)
{
    startGame();
    put(players[0], "Test Spark Charm", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *porter = enter(players[0], "Test Porter");
    ASSERT_TRUE(porter->setCounterByType("P1P1", 2));
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(aim(players[0], offer, bear), Response::RespOk);
    GameEventStorage ges;
    (void)resolve(players[0], offer, ges);
    EXPECT_NE(find(players[0], ZoneNames::TABLE, "Test Spark Charm"), nullptr);
    EXPECT_NE(noticeText(ges), QString());
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
}

TEST_F(CounterLineFiltersTest, ALineAboutTriggersStopsATriggersTimeTravel)
{
    startGame();
    put(players[0], "Test Spark Charm", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType("time", 2));
    (void)enter(players[0], "Test Walker");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk); // add
    EXPECT_NE(find(players[0], ZoneNames::TABLE, "Test Spark Charm"), nullptr);
    EXPECT_EQ(countersOf(bear, "time"), 2);
}

// A counter with no name is put by its id, and that put is checked as the effect runs too.
TEST_F(CounterLineFiltersTest, ALineAboutTriggersStopsATriggerDoublingAnUnnamedCounter)
{
    startGame();
    put(players[0], "Test Spark Charm", ZoneNames::GRAVE);
    Server_Card *mimic = enter(players[0], "Test Mimic");
    ASSERT_TRUE(mimic->setCounter(0, 2));
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_NE(find(players[0], ZoneNames::TABLE, "Test Spark Charm"), nullptr);
    EXPECT_NE(noticeText(ges), QString());
    EXPECT_EQ(mimic->getCounter(0), 2);
}

TEST_F(CounterLineFiltersTest, ALineAboutTriggersStopsATriggerProliferatingAnUnnamedCounter)
{
    startGame();
    put(players[0], "Test Spark Charm", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounter(0, 2));
    (void)enter(players[0], "Test Herald");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk); // the bear
    EXPECT_NE(find(players[0], ZoneNames::TABLE, "Test Spark Charm"), nullptr);
    EXPECT_EQ(bear->getCounter(0), 2);
}

// CR 702.165a: backup is a triggered ability, though it never goes on the stack here.
TEST_F(CounterLineFiltersTest, ALineAboutTriggersStopsBackupCounters)
{
    startGame();
    put(players[0], "Test Spark Charm");
    Server_Card *bird = enter(players[0], "Test Backup");
    ASSERT_NE(bird, nullptr);
    EXPECT_EQ(countersOf(bird, "P1P1"), 0);
    EXPECT_NE(noticeText(*last), QString());
}
