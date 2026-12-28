/** @file combat_undo_attack_bonus_test.cpp
 *  @brief Undoing combat damage once a bonus that only applies while attacking has ended with combat (#3172), played
 *         with the commands a client sends (processGameCommand). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/remembered_object.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        for (const GameEvent &event : cont.event_list()) {
            if (event.HasExtension(Event_SetCardAttr::ext) &&
                event.GetExtension(Event_SetCardAttr::ext).attribute() == AttrPT) {
                ptSent.append(QString::fromStdString(event.GetExtension(Event_SetCardAttr::ext).attr_value()));
            }
        }
    }
    QStringList ptSent; ///< every P/T this client was told
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"squirrel", "Name:Test Squirrel\nManaCost:G\nTypes:Creature Squirrel\nPT:1/1\n"},
    {"martyr", "Name:Test Martyr\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
               "Execute$ TrigGain | TriggerDescription$ When CARDNAME dies, you gain 1 life.\n"
               "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"scout", "Name:Test Scout\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
              "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
              "Execute$ TrigGain | TriggerDescription$ Whenever CARDNAME deals combat damage to a player, you gain 1 "
              "life.\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"bell", "Name:Test Bell\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ Phase | Phase$ Main2 | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigGain | "
             "TriggerDescription$ At the beginning of your postcombat main phase, you gain 1 life.\n"
             "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"giant", "Name:Test Giant\nManaCost:3 R\nTypes:Creature Giant\nPT:4/4\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 R\nTypes:Creature Ogre\nPT:5/5\n"},
    {"charge", "Name:Test Charge\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | "
               "Duration$ UntilEndOfCombat\n"},
    {"shell", "Name:Test Shell\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumDef$ +3 | "
              "Duration$ UntilEndOfCombat\n"},
    {"growth", "Name:Test Growth\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"riddle", "Name:Test Riddle\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Creature.attacking+YouCtrl | AddPower$ X | "
               "Description$ Attacking creatures you control get +X/+0.\nSVar:X:Count$TestNothingTheServerReads\n"},
    {"blast", "Name:Test Blast\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"rite", "Name:Test Rite\nManaCost:B\nTypes:Instant\nA:SP$ Sacrifice | Defined$ You | SacValid$ Creature\n"},
    {"altar", "Name:Test Altar\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"dusk", "Name:Test Dusk\nManaCost:1 U\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ End of Turn | "
             "AfterPhase$ End of Turn\n"},
    {"borrow", "Name:Test Borrow\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT\n"},
    {"lord", "Name:Test Lord\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
             "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddToughness$ 1 | "
             "Description$ Other creatures you control get +0/+1.\n"},
    // Shuffles a creature it would damage into its owner's library.
    {"angel", "Name:Test Angel\nManaCost:1 U\nTypes:Creature Angel\nPT:2/9\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.Self | ValidTarget$ Creature.Other | "
              "ReplaceWith$ ShuffleCreature | AlwaysReplace$ True | PreventionEffect$ True\n"
              "SVar:ShuffleCreature:DB$ ChangeZone | Defined$ ReplacedTarget | Origin$ Battlefield | "
              "Destination$ Library | Shuffle$ True\n"},
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Creature.attacking+YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
               "Description$ Attacking creatures you control get +1/+1.\n"},
    {"sword", "Name:Test Sword\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CombatUndoAttackBonusTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void attachCard(Server_Player *owner, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static constexpr int kMainOne = 3;
    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kCombatDamage = 7;
    static constexpr int kMainTwo = 9;

    /// Sends @p command the way a client does, with everything the server does after a command.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves the game to @p phase, unless the server's own step advance already did.
    void goTo(int phase)
    {
        if (game->getActivePhase() != phase) {
            GameCommand command;
            command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
            ASSERT_EQ(send(players[0], command), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePhase(), phase);
    }

    Response::ResponseCode attack(const Server_Card *card, int defender = 1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_defender_player_id(players[defender]->getPlayerId());
        cmd->set_defender_card_id(-1);
        return send(players[0], command);
    }

    Response::ResponseCode block(const Server_Card *blocker, const Server_Card *attacker)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareBlocker::ext);
        cmd->set_card_id(blocker->getId());
        cmd->set_attacker_player_id(players[0]->getPlayerId());
        cmd->set_attacker_card_id(attacker->getId());
        return send(players[1], command);
    }

    Response::ResponseCode confirm(Server_Player *player, bool blockers)
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)
            ->set_step(blockers ? Command_ConfirmCombat::BLOCKERS : Command_ConfirmCombat::ATTACKERS);
        return send(player, command);
    }

    Response::ResponseCode dealDamage()
    {
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
        return send(players[0], command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// Player 0 sacrifices @p creature to @p altar for mana.
    Response::ResponseCode sacrificeForMana(const Server_Card *altar, const Server_Card *creature)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(altar->getId());
        cmd->set_ability_index(0);
        cmd->set_sacrifice_card_id(creature->getId());
        return send(players[0], command);
    }

    /// Player 0 undoes mana until Test Bear is back. When the mana went with a step, undoing that comes first.
    void undoManaUntilTheBearIsBack()
    {
        for (int i = 0; i < 4 && !onTableCalled(players[0], "Test Bear"); ++i) {
            GameCommand command;
            command.MutableExtension(Command_UndoMana::ext);
            ASSERT_EQ(send(players[0], command), Response::RespOk);
        }
        ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Sends an undo that has to be refused; the reason the player is given.
    QString refusedUndo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_NE(player->processGameCommand(command, rc, ges), Response::RespOk);
        QString reason;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::UNDO_RESOLVE_FAILED) {
                reason = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        ges.sendToGame(game);
        return reason;
    }

    /// The player types @p pt on their own creature.
    Response::ResponseCode edit(Server_Player *player, const Server_Card *card, const char *pt)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(pt);
        return send(player, command);
    }

    /// Player 0 casts Test Charge on @p target, a creature of player @p owner: the spell on the stack, aimed.
    Server_Card *castOn(const Server_Card *target, const char *name = "Test Charge", int owner = 0)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(players[owner]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        return spell;
    }

    /// An effect of @p source that lasts until @p watched (and @p also) left the battlefield, at most for @p duration;
    /// its id.
    int addWatchingEffect(Server_Card *source,
                          Server_Card *watched,
                          Server_Card *also = nullptr,
                          const serverrules::Duration &duration = {})
    {
        EffectStatic effect;
        effect.duration = duration;
        effect.controllerId = players[0]->getPlayerId();
        effect.sourcePlayerId = players[0]->getPlayerId();
        effect.sourceCardId = source->getId();
        effect.sourceCard = source;
        effect.remembers = true;
        effect.remembered = {recordObject(watched)};
        if (also) {
            effect.remembered.append(recordObject(also));
        }
        effect.exileOnMoved = true;
        return game->addEffectStatic(effect);
    }

    /// The cards the effect @p id watches, those that are there.
    QList<const Server_Card *> watchedBy(int id) const
    {
        QList<const Server_Card *> cards;
        for (const EffectStatic &effect : game->getEffectStatics()) {
            for (const RememberedObject &object : effect.remembered) {
                if (effect.id == id && serverrules::rememberedObjectPresent(game, object)) {
                    cards.append(object.card);
                }
            }
        }
        return cards;
    }

    bool effectRuns(int id) const
    {
        const QList<EffectStatic> &effects = game->getEffectStatics();
        return std::any_of(effects.cbegin(), effects.cend(), [id](const EffectStatic &each) { return each.id == id; });
    }

    Response::ResponseCode sendNextTurn()
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(players[0], command);
    }

    /// @p card of player 0 gets -0/-3 until the turn of player 1.
    void shrinkUntilTheNextTurn(const Server_Card *card)
    {
        EndOfTurnBuff shrink;
        shrink.targetPlayerId = players[0]->getPlayerId();
        shrink.targetCardId = card->getId();
        shrink.addToughness = -3;
        shrink.duration = serverrules::Duration::untilTurnOf(players[1]->getPlayerId());
        game->addEotBuffs({shrink});
    }

    /// Player 0 makes a 2/2 Test Bear token.
    Server_Card *bearToken()
    {
        const QList<Server_Card *> before = zone(players[0], ZoneNames::TABLE)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_name("Test Bear");
        cmd->set_pt("2/2");
        cmd->set_destroy_on_zone_change(true);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        ADD_FAILURE() << "no token";
        return nullptr;
    }

    static Server_Card *onTableCalled(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// @p blocker has to block @p attacker this turn if able.
    void requireBlock(const Server_Card *blocker, const Server_Card *attacker)
    {
        EndOfTurnBuff mustBlock;
        mustBlock.targetPlayerId = players[1]->getPlayerId();
        mustBlock.targetCardId = blocker->getId();
        mustBlock.mustBlockAttackerPlayerId = players[0]->getPlayerId();
        mustBlock.mustBlockAttackerCardId = attacker->getId();
        game->addEotBuffs({mustBlock});
    }

    /// Player 0 takes the bear of player 1 until end of turn; the bear.
    Server_Card *borrowTheBear()
    {
        const Server_Card *bear = put(players[1], "Test Bear");
        EXPECT_EQ(resolve(players[0], castOn(bear, "Test Borrow", 1)), Response::RespOk);
        return onTableCalled(players[0], "Test Bear");
    }

    /// @p action is to be done to @p card of player 0; it belongs to @p creator.
    void addDuty(const Server_Card *card,
                 const Server_Player *creator,
                 rules::TokenEffect::EndStep action,
                 const QString &source = "Test Growth")
    {
        EndStepDuty duty;
        duty.playerId = players[0]->getPlayerId();
        duty.cardId = card->getId();
        duty.card = card;
        duty.action = int(action);
        duty.creatorId = creator->getPlayerId();
        duty.source = source;
        game->addEndStepDuty(duty);
    }

    /// @p target of player 0 gets +2/+0 for as long as @p source stays on the battlefield.
    void pumpWhile(const Server_Card *source, const Server_Card *target)
    {
        EndOfTurnBuff pump;
        pump.targetPlayerId = players[0]->getPlayerId();
        pump.targetCardId = target->getId();
        pump.addPower = 2;
        pump.duration.kind = serverrules::Duration::Kind::WhileSource;
        pump.duration.sourceKey = reinterpret_cast<quintptr>(source);
        pump.duration.sourceZoneChanges = source->getZoneChanges();
        game->addEotBuffs({pump});
    }

    /// Two spells kill the pumped creature and the creature its pump comes from, in either order. Undoing both brings
    /// the pump back.
    void killAndUndoTiedPump(Server_Card *source, bool sourceFirst)
    {
        Server_Card *pumped = put(players[0], "Test Squirrel");
        pumpWhile(source, pumped);
        const QString sourceName = source->getName();
        ASSERT_EQ(resolve(players[0], castOn(sourceFirst ? source : pumped, "Test Doom")), Response::RespOk);
        ASSERT_EQ(resolve(players[0], castOn(sourceFirst ? pumped : source, "Test Doom")), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], sourceName), nullptr);
        ASSERT_EQ(onTableCalled(players[0], "Test Squirrel"), nullptr);
        // Two deaths, and the arrow of the second spell between them.
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(undo(players[0]), Response::RespOk);
        }
        ASSERT_NE(onTableCalled(players[0], sourceName), nullptr);
        pumped = onTableCalled(players[0], "Test Squirrel");
        ASSERT_NE(pumped, nullptr);
        EXPECT_EQ(pumped->getPT(), "3/1");
        EXPECT_EQ(game->getEotBuffs().size(), 1);
    }

    /// All damage @p source would deal to player 1 this turn is prevented.
    void shieldFrom(const Server_Card *source)
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = players[1]->getPlayerId();
        shield.preventAmount = EndOfTurnBuff::kPreventAll;
        shield.preventSourcePlayerId = players[0]->getPlayerId();
        shield.preventSourceCardId = source->getId();
        shield.preventSourceZoneChanges = source->getZoneChanges();
        game->addEotBuffs({shield});
    }

    /// Player 0 undoes until no temporary effect is left: the arrows of spells back on the stack, then the pump.
    void undoThePump()
    {
        for (int i = 0; i < 4 && !game->getEotBuffs().isEmpty(); ++i) {
            ASSERT_EQ(undo(players[0]), Response::RespOk);
        }
        EXPECT_TRUE(game->getEotBuffs().isEmpty());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// @p attacker attacks player 1 and @p blocker blocks it, up to the combat damage step.
    void attackAndBlock(Server_Card *attacker, Server_Card *blocker)
    {
        goTo(kDeclareAttackers);
        ASSERT_EQ(attack(attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[0], false), Response::RespOk);
        goTo(kDeclareBlockers);
        ASSERT_EQ(block(blocker, attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    }
};

/// The state right before the damage: the attack is on, with its bonus.
#define EXPECT_ATTACKING_AGAIN(card, pt)                                                                               \
    EXPECT_EQ(game->getActivePhase(), kCombatDamage);                                                                  \
    EXPECT_TRUE(game->getCombat().isActive());                                                                         \
    EXPECT_TRUE((card)->getAttacking());                                                                               \
    EXPECT_EQ((card)->getDamage(), 0);                                                                                 \
    EXPECT_EQ((card)->getPT(), pt)

TEST_F(CombatUndoAttackBonusTest, UndoBringsLifeAndBonusBackAndTheCombatCanBeDoneAgain)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo) << "the server moves on by itself";
        EXPECT_EQ(life(players[1]), 37);
        EXPECT_EQ(bear->getPT(), "2/2");
        uis[2]->ptSent.clear();
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(uis[2]->ptSent, QStringList{"3/3"}) << "the other clients are told";
        EXPECT_EQ(life(players[1]), 40);
        EXPECT_ATTACKING_AGAIN(bear, "3/3");
    }
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(CombatUndoAttackBonusTest, BlockerThatDiedComesBack)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    attackAndBlock(bear, put(players[1], "Test Squirrel"));
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        EXPECT_EQ(onTableCalled(players[1], "Test Squirrel"), nullptr);
        EXPECT_EQ(bear->getDamage(), 1);
        EXPECT_EQ(bear->getPT(), "2/2");
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *squirrel = onTableCalled(players[1], "Test Squirrel");
        ASSERT_NE(squirrel, nullptr);
        EXPECT_EQ(squirrel->getDamage(), 0);
        EXPECT_EQ(squirrel->getPT(), "1/1");
        EXPECT_ATTACKING_AGAIN(bear, "3/3");
    }
}

// Two attack, so the bonus of the one that lives ends with the step change.
TEST_F(CombatUndoAttackBonusTest, AttackerThatDiedComesBackWithItsBonus)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *giant = put(players[1], "Test Giant");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(block(giant, bear), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_EQ(giant->getDamage(), 3);
    EXPECT_EQ(life(players[1]), 38);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *back = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(back, nullptr);
    EXPECT_ATTACKING_AGAIN(back, "3/3");
    EXPECT_ATTACKING_AGAIN(squirrel, "2/2");
    EXPECT_EQ(giant->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_EQ(giant->getDamage(), 3);
}

// 2 damage does not kill the attacking 3/3, but it is lethal for the 2/2 it is after combat (#3229): it dies as the
// server moves on, and one undo takes back its death and the damage.
TEST_F(CombatUndoAttackBonusTest, CreatureThatDiesAsTheBonusEndsComesBackWithTheDamageUndone)
{
    startGame();
    put(players[0], "Test Banner");
    attackAndBlock(put(players[0], "Test Bear"), put(players[1], "Test Bear"));
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr) << "a 2/2 with 2 damage, before any other command";
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
        EXPECT_EQ(onTableCalled(players[1], "Test Bear"), nullptr);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "3/3");
        const Server_Card *blocker = onTableCalled(players[1], "Test Bear");
        ASSERT_NE(blocker, nullptr);
        EXPECT_EQ(blocker->getDamage(), 0);
        ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
        const CombatAttack attack = game->getCombat().getAttacks().first();
        EXPECT_EQ(attack.attackerCardId, bear->getId());
        EXPECT_EQ(attack.blockers, (QList<QPair<int, int>>{{players[1]->getPlayerId(), blocker->getId()}}));
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    }
}

// Its "dies" trigger is offered with the death and withdrawn with it.
TEST_F(CombatUndoAttackBonusTest, TriggerOfACreatureThatDiesAsTheBonusEndsIsWithdrawn)
{
    startGame();
    put(players[0], "Test Banner");
    attackAndBlock(put(players[0], "Test Martyr"), put(players[1], "Test Bear"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(onTableCalled(players[0], "Test Martyr"), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the trigger";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    const Server_Card *martyr = onTableCalled(players[0], "Test Martyr");
    ASSERT_NE(martyr, nullptr);
    EXPECT_ATTACKING_AGAIN(martyr, "3/3");
}

// A trigger of the damage holds the step change, so the creature dies in the command that resolves it. One undo takes
// back the resolve, the step change and the death; the next one the damage.
TEST_F(CombatUndoAttackBonusTest, CreatureThatDiesAfterTheLastCombatTriggerResolvesComesBackWithIt)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *scout = put(players[0], "Test Scout");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(scout), Response::RespOk);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kCombatDamage) << "held by the trigger";
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
        ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        EXPECT_EQ(life(players[0]), 41);
        EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(game->getActivePhase(), kCombatDamage);
        EXPECT_EQ(life(players[0]), 40);
        EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the trigger waits again";
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_EQ(bear->getDamage(), 2);
        EXPECT_EQ(bear->getPT(), "3/3");
        EXPECT_TRUE(bear->getAttacking());
        EXPECT_TRUE(scout->getAttacking());
        ASSERT_EQ(game->getCombat().getAttacks().size(), 2);
        EXPECT_EQ(game->getCombat().getAttacks().at(0).attackerCardId, scout->getId());
        EXPECT_EQ(game->getCombat().getAttacks().at(1).attackerCardId, bear->getId());
    }
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "the damage";
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "3/3");
    EXPECT_ATTACKING_AGAIN(scout, "2/2");
    ASSERT_NE(onTableCalled(players[1], "Test Bear"), nullptr);
}

// The step change offered a trigger, so the damage can't be undone and the death is a step of its own. Undoing it
// keeps what the damage added to this turn's history.
TEST_F(CombatUndoAttackBonusTest, UndoingOnlyTheDeathKeepsTheDamageInTheTurnHistory)
{
    startGame();
    put(players[0], "Test Banner");
    put(players[0], "Test Bell");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the bell's trigger";
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_EQ(life(players[1]), 38) << "the damage stays";
    EXPECT_EQ(game->getTurnHistory()->combatDamageTaken.value(players[1]->getPlayerId()), 2);
    EXPECT_EQ(onTableCalled(players[1], "Test Bear"), nullptr);
}

// The bear is a 6/6 in combat, takes 5 and dies as a 5/5 once the attack bonus ends. Its pump ended with it, so the
// undo puts that back too, and what was to happen to it at the end step.
TEST_F(CombatUndoAttackBonusTest, PumpOfACreatureThatDiesAsTheBonusEndsComesBack)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Growth")), Response::RespOk);
    ASSERT_EQ(attacker->getPT(), "6/6");
    EndStepDuty duty;
    duty.playerId = players[0]->getPlayerId();
    duty.cardId = attacker->getId();
    duty.card = attacker;
    duty.source = "Test Growth";
    game->addEndStepDuty(duty);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_TRUE(game->getEotBuffs().isEmpty());
        EXPECT_TRUE(game->getEndStepDuties().isEmpty());
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "6/6");
        EXPECT_EQ(game->getEotBuffs().size(), 1);
        ASSERT_EQ(game->getEndStepDuties().size(), 1);
        EXPECT_EQ(game->getEndStepDuties().first().card, bear);
        ASSERT_NE(onTableCalled(players[1], "Test Ogre"), nullptr);
    }
}

// The same when the last combat trigger's resolve moves the game on: back to a 6/6 with 5 damage, which lives.
TEST_F(CombatUndoAttackBonusTest, PumpOfACreatureThatDiesAfterTheLastCombatTriggerComesBack)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *scout = put(players[0], "Test Scout");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(scout), Response::RespOk);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Growth")), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kCombatDamage) << "held by the trigger";
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getPT(), "6/6");
    EXPECT_EQ(bear->getDamage(), 5);
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "the damage";
    bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "6/6");
}

// The death is a step of its own here, and its undo leaves the game after combat: a 5/5 with 5 damage.
TEST_F(CombatUndoAttackBonusTest, PumpComesBackWhenOnlyTheDeathIsUndone)
{
    startGame();
    put(players[0], "Test Banner");
    put(players[0], "Test Bell");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Growth")), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getPT(), "5/5");
    EXPECT_EQ(bear->getDamage(), 5);
}

// A token comes back as a new object: both what ended with combat and what ended with the token find it.
TEST_F(CombatUndoAttackBonusTest, PumpsOfATokenThatDiesAsTheBonusEndsComeBack)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    Server_Card *blocker = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(token), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(token)), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(token, "Test Growth")), Response::RespOk);
    ASSERT_EQ(token->getPT(), "9/6");
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, token), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "9/6");
        ASSERT_EQ(game->getEotBuffs().size(), 2);
        EXPECT_EQ(game->getEotBuffs().at(0).sourceName, "Test Charge") << "in the order they were made";
        EXPECT_EQ(game->getEotBuffs().at(1).sourceName, "Test Growth");
    }
}

// After a resolve, the death of a token is a step of its own. The resolve can't be undone past it.
TEST_F(CombatUndoAttackBonusTest, ResolveBeforeTheDeathOfATokenRefuses)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *scout = put(players[0], "Test Scout");
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    Server_Card *blocker = put(players[1], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(scout), Response::RespOk);
    ASSERT_EQ(attack(token), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, token), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "the death";
    const Server_Card *back = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_FALSE(refusedUndo(players[0]).isEmpty());
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), back);
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(game->getActivePhase(), kMainTwo);
}

// Another creature has to block the one that died as the bonus ended: it still does once that one is back.
TEST_F(CombatUndoAttackBonusTest, MustBlockOfACreatureThatDiesAsTheBonusEndsComesBack)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *attacker = put(players[0], "Test Bear");
    requireBlock(put(players[1], "Test Squirrel"), attacker);
    attackAndBlock(attacker, put(players[1], "Test Bear"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "3/3");
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerCardId, bear->getId());
}

// The pump ended with the creature, so undoing the damage that killed it has to put the pump back too.
TEST_F(CombatUndoAttackBonusTest, PumpOfACreatureTheDamageKilledComesBack)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Growth")), Response::RespOk);
    ASSERT_EQ(attacker->getPT(), "5/5");
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "5/5");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

// The same for a token, which comes back as a new object, with both kinds of pump.
TEST_F(CombatUndoAttackBonusTest, PumpsOfATokenTheDamageKilledComeBack)
{
    startGame();
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    attackAndBlock(token, put(players[1], "Test Ogre"));
    ASSERT_EQ(resolve(players[0], castOn(token)), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(token, "Test Growth")), Response::RespOk);
    ASSERT_EQ(token->getPT(), "8/5");
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "8/5");
        ASSERT_EQ(game->getEotBuffs().size(), 2);
        EXPECT_EQ(game->getEotBuffs().at(0).sourceName, "Test Charge") << "in the order they were made";
        EXPECT_EQ(game->getEotBuffs().at(1).sourceName, "Test Growth");
    }
}

// An effect that ends when the creature it watches leaves runs again, and what was to happen at the end step is due.
TEST_F(CombatUndoAttackBonusTest, EffectAndDutyOfACreatureTheDamageKilledComeBack)
{
    startGame();
    Server_Card *source = put(players[0], "Test Squirrel");
    Server_Card *attacker = put(players[0], "Test Bear");
    const int effectId = addWatchingEffect(source, attacker);
    EndStepDuty duty;
    duty.playerId = players[0]->getPlayerId();
    duty.cardId = attacker->getId();
    duty.card = attacker;
    duty.source = "Test Growth";
    game->addEndStepDuty(duty);
    attackAndBlock(attacker, put(players[1], "Test Ogre"));
    ASSERT_TRUE(effectRuns(effectId));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_FALSE(effectRuns(effectId));
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "2/2");
    EXPECT_TRUE(effectRuns(effectId));
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().card, bear);
    // It still watches the same creature.
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_FALSE(effectRuns(effectId));
}

// Another creature has to block the one the damage killed: it still does once that one is back.
TEST_F(CombatUndoAttackBonusTest, MustBlockOfACreatureTheDamageKilledComesBack)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    requireBlock(put(players[1], "Test Squirrel"), attacker);
    attackAndBlock(attacker, put(players[1], "Test Ogre"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "2/2");
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerPlayerId, players[0]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerCardId, bear->getId());
}

// The same for a token, which comes back as a new object.
TEST_F(CombatUndoAttackBonusTest, MustBlockOfATokenTheDamageKilledComesBack)
{
    startGame();
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    requireBlock(put(players[1], "Test Squirrel"), token);
    attackAndBlock(token, put(players[1], "Test Ogre"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "2/2");
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerCardId, bear->getId());
}

// A pump that lasts only while the creature that gave it stays runs again once that one is back.
TEST_F(CombatUndoAttackBonusTest, PumpFromACreatureTheDamageKilledComesBack)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    const Server_Card *squirrel = put(players[0], "Test Squirrel");
    EndOfTurnBuff pump;
    pump.targetPlayerId = players[0]->getPlayerId();
    pump.targetCardId = squirrel->getId();
    pump.addPower = 2;
    pump.addToughness = 2;
    pump.duration.kind = serverrules::Duration::Kind::WhileSource;
    pump.duration.sourceKey = reinterpret_cast<quintptr>(attacker);
    pump.duration.sourceZoneChanges = attacker->getZoneChanges();
    game->addEotBuffs({pump});
    attackAndBlock(attacker, put(players[1], "Test Ogre"));
    ASSERT_EQ(squirrel->getPT(), "3/3");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_EQ(squirrel->getPT(), "1/1");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "2/2");
    EXPECT_EQ(squirrel->getPT(), "3/3");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

// The damage is replaced: the creature is shuffled away instead. Its pump comes back with it as well.
TEST_F(CombatUndoAttackBonusTest, PumpOfACreatureTheDamageMovedComesBack)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    attackAndBlock(attacker, put(players[1], "Test Angel"));
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Growth")), Response::RespOk);
    ASSERT_EQ(attacker->getPT(), "5/5");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "5/5");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

// A shield against one source knows a token by its id and zone changes, which it has again once it is back.
TEST_F(CombatUndoAttackBonusTest, ShieldAgainstATokenTheDamageKilledHoldsAgain)
{
    startGame();
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    shieldFrom(token);
    attackAndBlock(token, put(players[1], "Test Ogre"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "2/2");
    EXPECT_GT(game->preventShieldOf(players[1]->getPlayerId(), -1, bear), 0);
}

// The same for a card that comes back from the graveyard.
TEST_F(CombatUndoAttackBonusTest, ShieldAgainstACreatureTheDamageKilledHoldsAgain)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    shieldFrom(attacker);
    ASSERT_GT(game->preventShieldOf(players[1]->getPlayerId(), -1, attacker), 0);
    attackAndBlock(attacker, put(players[1], "Test Ogre"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "2/2");
    EXPECT_GT(game->preventShieldOf(players[1]->getPlayerId(), -1, bear), 0);
}

// And when a spell kills it.
TEST_F(CombatUndoAttackBonusTest, ShieldAgainstACreatureASpellKilledHoldsAgain)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    shieldFrom(creature);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_GT(game->preventShieldOf(players[1]->getPlayerId(), -1, bear), 0);
}

// The pumped creature and the source of its pump leave one after the other.
TEST_F(CombatUndoAttackBonusTest, TiedPumpComesBackWhenTheSourceDiedLast)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(killAndUndoTiedPump(put(players[0], "Test Bear"), false));
}

TEST_F(CombatUndoAttackBonusTest, TiedPumpComesBackWhenTheSourceDiedFirst)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(killAndUndoTiedPump(put(players[0], "Test Bear"), true));
}

TEST_F(CombatUndoAttackBonusTest, TiedPumpComesBackWhenItsTokenSourceDiedLast)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(killAndUndoTiedPump(bearToken(), false));
}

TEST_F(CombatUndoAttackBonusTest, TiedPumpComesBackWhenItsTokenSourceDiedFirst)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(killAndUndoTiedPump(bearToken(), true));
}

// A return the game noted before the effect was kept is not followed: a later object can have the address of one that
// is gone, and the pump must not be pointed at what the old return became.
TEST_F(CombatUndoAttackBonusTest, PumpDoesNotFollowAReturnNotedBeforeItWasKept)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    const Server_Card *decoy = put(players[0], "Test Ogre");
    Server_Card *pumped = put(players[0], "Test Squirrel");
    pumpWhile(source, pumped);
    Server_Game::ReturnedAs stale;
    stale.playerId = players[0]->getPlayerId();
    stale.cardId = source->getId();
    stale.key = reinterpret_cast<quintptr>(source);
    stale.zoneChanges = source->getZoneChanges();
    stale.now = const_cast<Server_Card *>(decoy);
    stale.nowKey = reinterpret_cast<quintptr>(decoy);
    stale.nowCardId = decoy->getId();
    game->returnedAs.append(stale);
    ASSERT_EQ(resolve(players[0], castOn(source, "Test Doom")), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(pumped, "Test Doom")), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
    const Server_Card *back = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(back, nullptr);
    ASSERT_NE(onTableCalled(players[0], "Test Squirrel"), nullptr);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().duration.sourceKey, reinterpret_cast<quintptr>(back));
}

// The source is back itself, so the pump is tied to it, whatever else that came back meanwhile had its address before.
TEST_F(CombatUndoAttackBonusTest, TiedPumpStaysWithItsSourceWhenAnotherReturnHadItsAddress)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *decoy = put(players[0], "Test Ogre");
    pumpWhile(source, put(players[0], "Test Squirrel"));
    Server_Game::ReturnedAs other;
    other.playerId = players[0]->getPlayerId();
    other.cardId = decoy->getId();
    other.key = reinterpret_cast<quintptr>(source);
    other.zoneChanges = source->getZoneChanges() + 2; // what the source has once it left and is back
    other.now = decoy;
    other.nowKey = reinterpret_cast<quintptr>(decoy);
    other.nowCardId = decoy->getId();
    ASSERT_EQ(resolve(players[0], castOn(source, "Test Doom")), Response::RespOk);
    ASSERT_TRUE(game->getEotBuffs().isEmpty());
    game->returnedAs.append(other);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *back = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(back, nullptr);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().duration.sourceKey, reinterpret_cast<quintptr>(back));
}

// The same in one step change: the lord dies as the attack bonus ends, and the token its pump comes from only then,
// without the lord's toughness.
TEST_F(CombatUndoAttackBonusTest, TiedPumpComesBackWhenItsSourceDiesRightAfterTheCreature)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    pumpWhile(token, lord);
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(lord), Response::RespOk);
    ASSERT_EQ(attack(token), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, lord), Response::RespOk);
    ASSERT_EQ(block(other, token), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(lord->getPT(), "5/3");
    ASSERT_EQ(token->getPT(), "3/4");
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Lord"), nullptr);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *back = onTableCalled(players[0], "Test Lord");
        ASSERT_NE(back, nullptr);
        ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_ATTACKING_AGAIN(back, "5/3");
        EXPECT_EQ(game->getEotBuffs().size(), 1);
    }
}

// A card that comes back from the library has a new id, which the shield doesn't know, so the undo refuses.
TEST_F(CombatUndoAttackBonusTest, DamageThatMovedACreatureAShieldNamesIntoTheLibraryRefuses)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    shieldFrom(attacker);
    attackAndBlock(attacker, put(players[1], "Test Angel"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    const QString reason = refusedUndo(players[0]);
    EXPECT_TRUE(reason.contains("ended with these deaths")) << reason.toStdString();
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
}

// The same outside combat: damage of a spell or a destroy effect. The pump is the one its own spell made, so undoing
// that spell takes it away.
TEST_F(CombatUndoAttackBonusTest, PumpOfACreatureASpellKilledComesBack)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Growth")), Response::RespOk);
    ASSERT_EQ(creature->getPT(), "5/5");
    for (const char *spell : {"Test Blast", "Test Doom"}) {
        ASSERT_EQ(resolve(players[0], castOn(creature, spell)), Response::RespOk) << spell;
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr) << spell;
        EXPECT_TRUE(game->getEotBuffs().isEmpty()) << spell;
        ASSERT_EQ(undo(players[0]), Response::RespOk) << spell;
        creature = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(creature, nullptr) << spell;
        EXPECT_EQ(creature->getPT(), "5/5") << spell;
        EXPECT_EQ(creature->getDamage(), 0) << spell;
        EXPECT_EQ(game->getEotBuffs().size(), 1) << spell;
    }
    undoThePump();
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(creature->getPT(), "2/2");
}

// The combat is over by the time of the undo, without an undo entry of its own: a pump until end of combat stays over.
TEST_F(CombatUndoAttackBonusTest, PumpThatEndedSinceTheDeathStaysOver)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Growth")), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(creature)), Response::RespOk);
    ASSERT_EQ(creature->getPT(), "8/5");
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(kMainTwo);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    EXPECT_EQ(creature->getPT(), "5/5");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

// The same with a turn in between: what lasts until the player's next turn is still on, what ended with the turn isn't.
TEST_F(CombatUndoAttackBonusTest, PumpUntilYourNextTurnComesBackInTheTurnOfAnother)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Growth")), Response::RespOk);
    EndOfTurnBuff pump;
    pump.targetPlayerId = players[0]->getPlayerId();
    pump.targetCardId = creature->getId();
    pump.addPower = 1;
    pump.duration = serverrules::Duration::untilTurnOf(players[0]->getPlayerId());
    game->addEotBuffs({pump});
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(creature->getPT(), "3/2");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

// What was to happen to a creature at the end step is due again only while that end step is still to come.
TEST_F(CombatUndoAttackBonusTest, EndStepDutyIsDueAgainOnlyBeforeItsEndStep)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    addDuty(creature, players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    ASSERT_TRUE(game->getEndStepDuties().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().card, creature);

    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(Server_Game::END_PHASE);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty()) << "not at the end step of the next turn";
}

// With a turn in between: the end step of the one player is over, that of the other is still to come.
TEST_F(CombatUndoAttackBonusTest, DutyOfAnotherPlayersEndStepIsStillDueInTheirTurn)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    addDuty(creature, players[0], rules::TokenEffect::EndStep::YourExile);
    addDuty(creature, players[1], rules::TokenEffect::EndStep::YourExile);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().creatorId, players[1]->getPlayerId());
}

// An end of combat that has begun since the death counts the same way.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyIsOverOnceThatCombatEnded)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(kMainTwo);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// A combat begins with its beginning of combat step: a death there is a death in that combat.
TEST_F(CombatUndoAttackBonusTest, DeathAtTheBeginningOfCombatIsPartOfThatCombat)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    const auto killAndUndoAt = [&](int phase) {
        ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        game->setActivePhase(phase);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), phase);
        creature = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(creature, nullptr);
    };
    game->setActivePhase(kDeclareAttackers - 1);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(resolve(players[0], castOn(creature)), Response::RespOk); // until end of combat
    ASSERT_NO_FATAL_FAILURE(killAndUndoAt(kDeclareAttackers - 1));
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(creature->getPT(), "5/2");
    ASSERT_NO_FATAL_FAILURE(killAndUndoAt(kMainTwo));
    EXPECT_TRUE(game->getEndStepDuties().isEmpty()) << "that combat is over";
    EXPECT_EQ(creature->getPT(), "2/2");
}

// It died before the combat, and it is another combat's beginning now: the one it waited for is over.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyIsOverInTheNextCombat)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(kDeclareAttackers - 1);
    game->setActivePhase(kDeclareAttackers);
    game->setActivePhase(kMainTwo);
    game->setActivePhase(kDeclareAttackers - 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// It died in the untap step. The upkeep of that turn is over once it is the next player's turn.
TEST_F(CombatUndoAttackBonusTest, UpkeepDutyIsOverAfterTheUpkeepOfTheTurnItDiedIn)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    game->setActivePhase(0);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::YourExileUpkeep);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeUpkeep);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), 0);
    game->setActivePhase(Server_Game::UPKEEP_PHASE);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// It dies as the turn ends, with the turn already counted as the next one. What ends or is due after that is over too.
TEST_F(CombatUndoAttackBonusTest, WhatEndsRightAfterADeathAtTheTurnsEndStaysOver)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Growth")), Response::RespOk);
    EndOfTurnBuff shrink;
    shrink.targetPlayerId = players[0]->getPlayerId();
    shrink.targetCardId = creature->getId();
    shrink.addToughness = -3;
    shrink.duration = serverrules::Duration::untilTurnOf(players[1]->getPlayerId());
    game->addEotBuffs({shrink});
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeUpkeep);
    Server_Card *source = put(players[0], "Test Banner");
    const int thisTurn = addWatchingEffect(source, creature);
    const int lasting =
        addWatchingEffect(source, creature, nullptr, serverrules::Duration::untilTurnOf(players[0]->getPlayerId()));
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    game->setActivePhase(Server_Game::UPKEEP_PHASE);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(creature->getPT(), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_FALSE(effectRuns(thisTurn)) << "it ended after the creature died, in the same change of turn";
    EXPECT_TRUE(effectRuns(lasting));
}

// A creature that dies as the turn ends had exiled a card until it leaves. A later check of the same change of turn
// returns that card. Undoing the return leaves it in exile: the creature is still gone, so there is no link to restore.
TEST_F(CombatUndoAttackBonusTest, ExiledCardStaysExiledWhenItsReturnAtTheTurnsEndIsUndone)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *exiled = put(players[1], "Test Squirrel", ZoneNames::EXILE);
    EffectStatic link;
    link.controllerId = players[0]->getPlayerId();
    link.sourcePlayerId = players[0]->getPlayerId();
    link.sourceCardId = host->getId();
    link.sourceCard = host;
    link.sourceZoneChanges = host->getZoneChanges();
    link.exileLink = true;
    link.remembers = true;
    link.duration = serverrules::Duration::permanent();
    link.remembered = {recordObject(exiled)};
    const int linkId = game->addEffectStatic(link);
    // This ends after the creature died, so the server checks the battlefield once more in the same change of turn.
    addWatchingEffect(put(players[0], "Test Banner"), put(players[0], "Test Ogre"));
    ASSERT_EQ(resolve(players[0], castOn(host, "Test Growth")), Response::RespOk);
    EndOfTurnBuff shrink;
    shrink.targetPlayerId = players[0]->getPlayerId();
    shrink.targetCardId = host->getId();
    shrink.addToughness = -3;
    shrink.duration = serverrules::Duration::untilTurnOf(players[1]->getPlayerId());
    game->addEotBuffs({shrink});
    ASSERT_TRUE(effectRuns(linkId));
    game->nextTurn();
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_NE(onTableCalled(players[1], "Test Squirrel"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(onTableCalled(players[1], "Test Squirrel"), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_FALSE(effectRuns(linkId));
}

// An effect that ended with the creature it watched is over once its own time has come too.
TEST_F(CombatUndoAttackBonusTest, EffectThatWouldHaveEndedSinceTheDeathStaysOver)
{
    startGame();
    Server_Card *source = put(players[0], "Test Banner");
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    const int thisCombat = addWatchingEffect(source, creature, nullptr, serverrules::Duration::endOfCombat());
    const int thisTurn = addWatchingEffect(source, creature);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    ASSERT_FALSE(effectRuns(thisTurn));
    game->setActivePhase(kMainTwo);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_FALSE(effectRuns(thisCombat));
    EXPECT_TRUE(effectRuns(thisTurn));
}

// The same with the change of turn in between.
TEST_F(CombatUndoAttackBonusTest, EffectUntilYourNextTurnComesBackInTheTurnOfAnother)
{
    startGame();
    Server_Card *source = put(players[0], "Test Banner");
    Server_Card *creature = put(players[0], "Test Bear");
    const int thisTurn = addWatchingEffect(source, creature);
    const int lasting =
        addWatchingEffect(source, creature, nullptr, serverrules::Duration::untilTurnOf(players[0]->getPlayerId()));
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->nextTurn();
    ASSERT_FALSE(effectRuns(lasting));
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_FALSE(effectRuns(thisTurn));
    EXPECT_TRUE(effectRuns(lasting));
}

// A creature taken until end of turn that died goes back to its owner when that turn is over.
TEST_F(CombatUndoAttackBonusTest, ControlThatWouldHaveEndedSinceTheDeathStaysOver)
{
    startGame();
    Server_Card *bear = borrowTheBear();
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(resolve(players[0], castOn(bear, "Test Doom")), Response::RespOk);
    game->nextTurn();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_NE(onTableCalled(players[1], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

// The same when it dies while the turn changes: control goes back last of all.
TEST_F(CombatUndoAttackBonusTest, ControlStaysOverWhenTheCreatureDiedAsTheTurnEnded)
{
    startGame();
    Server_Card *bear = borrowTheBear();
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(resolve(players[0], castOn(bear, "Test Growth")), Response::RespOk);
    EndOfTurnBuff shrink;
    shrink.targetPlayerId = players[0]->getPlayerId();
    shrink.targetCardId = bear->getId();
    shrink.addToughness = -3;
    shrink.duration = serverrules::Duration::untilTurnOf(players[1]->getPlayerId());
    game->addEotBuffs({shrink});
    game->nextTurn();
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(onTableCalled(players[1], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_NE(onTableCalled(players[1], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

// Undoing a later death puts the turn's own records back to before the combat, but the combat is still over.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyStaysOverWhenALaterDeathIsUndoneFirst)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Ogre");
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(other, "Test Doom")), Response::RespOk);
    for (const int phase : {kDeclareAttackers - 1, kDeclareAttackers, kMainTwo}) {
        game->setActivePhase(phase);
    }
    // Two deaths, and the arrow of the second spell between them.
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
    ASSERT_NE(onTableCalled(players[0], "Test Ogre"), nullptr);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// The same for two sacrifices for mana. The pumps and the duties of both are over.
TEST_F(CombatUndoAttackBonusTest, WhatEndedWithTheCombatStaysOverWhenTwoSacrificesForManaAreUndone)
{
    startGame();
    const Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Ogre");
    goTo(kMainOne);
    for (Server_Card *creature : {first, second}) {
        ASSERT_EQ(resolve(players[0], castOn(creature)), Response::RespOk); // until end of combat
        addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    }
    ASSERT_EQ(first->getPT(), "5/2");
    for (const Server_Card *creature : {first, second}) {
        ASSERT_EQ(sacrificeForMana(altar, creature), Response::RespOk);
    }
    ASSERT_TRUE(game->getEotBuffs().isEmpty());
    for (const int phase : {kDeclareAttackers - 1, kDeclareAttackers, kMainTwo}) {
        game->setActivePhase(phase);
    }
    ASSERT_NO_FATAL_FAILURE(undoManaUntilTheBearIsBack());
    ASSERT_NE(onTableCalled(players[0], "Test Ogre"), nullptr);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear")->getPT(), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// The sacrifice for mana is not part of what the undo of the phase takes back, so its record is still there when that
// combat ends for the second time. This end came after the sacrifice, also when it takes the place of the earlier one.
TEST_F(CombatUndoAttackBonusTest, WhatEndsAgainAfterAnUndoneStepStaysOverForAnOlderSacrificeForMana)
{
    startGame();
    const Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    goTo(kMainTwo);
    EndOfTurnBuff pump;
    pump.targetPlayerId = players[0]->getPlayerId();
    pump.targetCardId = creature->getId();
    pump.addPower = 3;
    pump.duration = serverrules::Duration::endOfCombat();
    game->addEotBuffs({pump});
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(sacrificeForMana(altar, creature), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kDeclareAttackers);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    goTo(kMainTwo);
    ASSERT_NO_FATAL_FAILURE(undoManaUntilTheBearIsBack());
    EXPECT_EQ(onTableCalled(players[0], "Test Bear")->getPT(), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// #3644: a combat without attackers ends too, on the way to the second main phase or to the next turn.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyIsDoneWhenNobodyAttacked)
{
    startGame();
    for (const bool turnEnds : {false, true}) {
        game->setActivePhase(kMainOne);
        const Server_Card *creature = put(players[0], "Test Bear");
        addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
        game->setActivePhase(kDeclareAttackers - 1);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), creature);
        if (turnEnds) {
            game->nextTurn();
        } else {
            game->setActivePhase(kMainTwo);
        }
        EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr) << turnEnds;
        EXPECT_TRUE(game->getEndStepDuties().isEmpty()) << turnEnds;
    }
}

// Back from the beginning of combat to the first main phase: the combat is still to come, and so is the duty.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyWaitsWhenTheTurnGoesBackBeforeTheCombat)
{
    startGame();
    const Server_Card *creature = put(players[0], "Test Bear");
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    game->setActivePhase(kDeclareAttackers - 1);
    game->setActivePhase(kMainOne);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), creature);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
}

// An extra end step right after the first does what was made in the first one, so that is over as well.
TEST_F(CombatUndoAttackBonusTest, DutyMadeInTheEndStepIsOverAfterAnExtraEndStep)
{
    startGame();
    const Server_Card *altar = put(players[0], "Test Altar");
    const Server_Card *creature = put(players[0], "Test Bear");
    game->setActivePhase(Server_Game::END_PHASE);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Dusk", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    ASSERT_EQ(sacrificeForMana(altar, creature), Response::RespOk);
    game->passTurn();
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_EQ(game->getActivePhase(), Server_Game::END_PHASE);
    ASSERT_NO_FATAL_FAILURE(undoManaUntilTheBearIsBack());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// A second upkeep in the same turn counts as well.
TEST_F(CombatUndoAttackBonusTest, UpkeepDutyIsOverAfterAnExtraUpkeep)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kMainOne);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeUpkeep);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(Server_Game::UPKEEP_PHASE);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// No combat came to its end since: the duty waits for the next one, also in another turn, and is done then.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyWaitsForTheCombatOfTheNextTurn)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    game->setActivePhase(kMainTwo);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->nextTurn();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(kDeclareAttackers);
    game->setActivePhase(kMainTwo);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// The phase set back within the combat doesn't end it.
TEST_F(CombatUndoAttackBonusTest, PumpUntilEndOfCombatIsStillOnWhenThePhaseIsSetBack)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(resolve(players[0], castOn(creature)), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(kDeclareAttackers - 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(creature->getPT(), "5/2");
}

// An undo that takes back what an end step did gives that creature its duty again, and also the one that died before.
TEST_F(CombatUndoAttackBonusTest, DutyIsDueAgainOnceItsEndStepIsUndone)
{
    startGame();
    Server_Card *died = put(players[0], "Test Bear");
    addDuty(died, players[0], rules::TokenEffect::EndStep::Sacrifice);
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *sword = put(players[0], "Test Sword");
    ASSERT_NE(ogre, nullptr);
    ASSERT_NE(sword, nullptr);
    attachCard(players[0], sword, ogre);
    ASSERT_EQ(sword->getParentCard(), ogre);
    addDuty(ogre, players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(resolve(players[0], castOn(died, "Test Doom")), Response::RespOk);
    game->setActivePhase(Server_Game::END_PHASE);
    ASSERT_EQ(onTableCalled(players[0], "Test Ogre"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ogre = onTableCalled(players[0], "Test Ogre");
    ASSERT_NE(ogre, nullptr);
    EXPECT_EQ(sword->getParentCard(), ogre) << "undo puts the Equipment back on the restored Ogre";
    EXPECT_TRUE(ogre->getAttachedCards().contains(sword));
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_EQ(game->getEndStepDuties().size(), 2);
}

// Also in the next turn: both duties wait for the next end step then.
TEST_F(CombatUndoAttackBonusTest, DutyIsDueAgainWhenItsEndStepIsUndoneInTheNextTurn)
{
    startGame();
    Server_Card *died = put(players[0], "Test Bear");
    addDuty(died, players[0], rules::TokenEffect::EndStep::Sacrifice);
    addDuty(put(players[0], "Test Ogre"), players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(resolve(players[0], castOn(died, "Test Doom")), Response::RespOk);
    game->setActivePhase(Server_Game::END_PHASE);
    game->nextTurn();
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Ogre"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_EQ(game->getEndStepDuties().size(), 2);
}

// Which rule groups an undone Snapshot entry (a step, an arrow, a cast) puts back. An entry holds the groups its
// command changed. The effects (pumps, Effects, control, duties), the passed moments and the marks used to be one
// group.
//
//   effects + moments  Apart. An effect that ends at a moment changes both, so both are in that entry. A new effect,
//                      one that ends with its source, or a moment that ended nothing changes one, and the other is
//                      still right.
//   effects + marks    Apart. Every command changes the marks, and a record undone since can have put effects back on a
//                      new token, which the old list doesn't name. Two marks name an effect by its id (the offers it
//                      made and the state trigger latches). Older marks only know ids given out before them. A mark
//                      that names an id an entry gave out was made in that entry or later, so it goes back too.
//   moments + marks    Apart. No mark names a moment.
//   effects, moments   Together, when a change of turn or phase since has no entry of its own (a death in it has the
//     + turn, phase    record). The turn goes back over that change, so what ended in it has to as well. When a record
//                      undone since took its moments back, it also gave back what ended: then they stay.
//   counters for timestamps, moments and combats   Never go back: what stays can have a later number.
//
// Tests: the arrow in EndOfCombatDutyStaysOverWhenALaterDeathIsUndoneFirst and TiedPumpsOfTwoTokens..., and these
// three.
TEST_F(CombatUndoAttackBonusTest, WhatAnUndoneCombatGaveBackToATokenStaysWhenThePhaseGoesBackToo)
{
    startGame();
    goTo(kMainOne);
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    pumpWhile(token, put(players[0], "Test Squirrel"));
    addDuty(token, players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(resolve(players[0], castOn(token, "Test Shell")), Response::RespOk); // until end of combat
    shrinkUntilTheNextTurn(token);
    attackAndBlock(put(players[0], "Test Ogre"), put(players[1], "Test Bear"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(onTableCalled(players[0], "Test Squirrel")->getPT(), "1/1");
    // Player 1 blocked, and only that player can undo it without being asked.
    for (int i = 0; i < 12 && game->getActivePhase() != kMainOne; ++i) {
        Server_Player *owner = players[qMax(0, game->lastUndoEntry().casterPlayerId)];
        ASSERT_EQ(undo(owner), Response::RespOk) << i;
    }
    ASSERT_EQ(game->getActivePhase(), kMainOne);
    token = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(onTableCalled(players[0], "Test Squirrel")->getPT(), "3/1");
    // The duty of the token that died stays in the list until its end step, but no longer finds a card.
    const QList<EndStepDuty> &duties = game->getEndStepDuties();
    EXPECT_EQ(std::count_if(duties.cbegin(), duties.cend(),
                            [&](const EndStepDuty &duty) { return game->endStepDutyCard(duty) == token; }),
              1);
}

// A creature sacrificed for mana between the two stays gone when the turn goes back. Its duty comes back with it, once,
// also the exile of an unearthed creature, which no record holds.
TEST_F(CombatUndoAttackBonusTest, DutyOfACreatureSacrificedForManaComesBackOnceAfterTheTurnWentBack)
{
    for (const bool unearthed : {false, true}) {
        SCOPED_TRACE(unearthed);
        startGame();
        goTo(kMainOne);
        const Server_Card *altar = put(players[0], "Test Altar");
        const Server_Card *creature = put(players[0], "Test Bear");
        Server_Card *shrunk = put(players[0], "Test Squirrel");
        if (unearthed) {
            addDuty(creature, players[0], rules::TokenEffect::EndStep::Exile, Server_Game::UNEARTH_DUTY);
        } else {
            addDuty(creature, players[0], rules::TokenEffect::EndStep::Sacrifice);
        }
        ASSERT_EQ(resolve(players[0], castOn(shrunk, "Test Growth")), Response::RespOk);
        shrinkUntilTheNextTurn(shrunk);
        const int turn = game->getTurnNumber();
        goTo(kDeclareAttackers - 1);
        ASSERT_EQ(sacrificeForMana(altar, creature), Response::RespOk);
        ASSERT_EQ(sendNextTurn(), Response::RespOk);
        ASSERT_NE(game->getTurnNumber(), turn);
        ASSERT_EQ(onTableCalled(players[0], "Test Squirrel"), nullptr);
        for (int i = 0; i < 4 && (game->getTurnNumber() != turn || game->getActivePhase() != kMainOne); ++i) {
            ASSERT_EQ(undo(players[0]), Response::RespOk);
        }
        ASSERT_EQ(game->getTurnNumber(), turn);
        ASSERT_NO_FATAL_FAILURE(undoManaUntilTheBearIsBack());
        if (!unearthed) {
            EXPECT_EQ(game->getEndStepDuties().size(), 1);
        }
        game->setActivePhase(Server_Game::END_PHASE);
        EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), unearthed ? 1 : 0);
        EXPECT_TRUE(game->getEndStepDuties().isEmpty());
        delete game;
        game = nullptr;
    }
}

// The death of a creature as the turn changes is the only entry of that change. The undo of the phase change before it
// takes the turn back, so what ended with the turn is there again, also for a creature that died even earlier.
TEST_F(CombatUndoAttackBonusTest, WhatEndedWithTheTurnIsThereAgainWhenAnEarlierPhaseChangeIsUndone)
{
    startGame();
    goTo(kMainOne);
    Server_Card *died = put(players[0], "Test Bear");
    Server_Card *stays = put(players[0], "Test Ogre");
    Server_Card *shrunk = put(players[0], "Test Squirrel");
    for (Server_Card *creature : {died, stays, shrunk}) {
        ASSERT_EQ(resolve(players[0], castOn(creature, "Test Growth")), Response::RespOk);
    }
    shrinkUntilTheNextTurn(shrunk);
    addDuty(stays, players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(resolve(players[0], castOn(died, "Test Doom")), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 3);
    const int turn = game->getTurnNumber();
    goTo(kDeclareAttackers - 1);
    ASSERT_EQ(sendNextTurn(), Response::RespOk);
    ASSERT_NE(game->getTurnNumber(), turn);
    ASSERT_EQ(onTableCalled(players[0], "Test Squirrel"), nullptr);
    ASSERT_EQ(onTableCalled(players[0], "Test Ogre"), nullptr);

    for (int i = 0; i < 4 && (game->getTurnNumber() != turn || game->getActivePhase() != kMainOne); ++i) {
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
    ASSERT_EQ(game->getTurnNumber(), turn);
    ASSERT_EQ(game->getActivePhase(), kMainOne);
    ASSERT_NE(onTableCalled(players[0], "Test Squirrel"), nullptr);
    ASSERT_NE(onTableCalled(players[0], "Test Ogre"), nullptr);
    EXPECT_EQ(onTableCalled(players[0], "Test Ogre")->getPT(), "8/8");
    EXPECT_EQ(game->getEotBuffs().size(), 3);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "the spell that killed the Bear";
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear")->getPT(), "5/5");
    EXPECT_EQ(game->getEotBuffs().size(), 4);
}

// An end step the phase was set back from and to again is one more: a duty made in between is over after it.
TEST_F(CombatUndoAttackBonusTest, DutyMadeBetweenTwoEndStepsIsOverAfterTheSecond)
{
    startGame();
    const Server_Card *altar = put(players[0], "Test Altar");
    const Server_Card *creature = put(players[0], "Test Bear");
    game->setActivePhase(Server_Game::END_PHASE);
    game->setActivePhase(kMainTwo);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::Sacrifice);
    ASSERT_EQ(sacrificeForMana(altar, creature), Response::RespOk);
    game->setActivePhase(Server_Game::END_PHASE);
    ASSERT_NO_FATAL_FAILURE(undoManaUntilTheBearIsBack());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// The combat has begun at its beginning of combat step, so a duty of a creature that died there is over by main 2.
TEST_F(CombatUndoAttackBonusTest, EndOfCombatDutyOfACreatureThatDiedInBeginningOfCombatIsOverInMainTwo)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    goTo(kDeclareAttackers - 1);
    addDuty(creature, players[0], rules::TokenEffect::EndStep::SacrificeCombat);
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Doom")), Response::RespOk);
    game->setActivePhase(kMainTwo);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_NE(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// Two tokens that leave in one step each get their own pump source back.
TEST_F(CombatUndoAttackBonusTest, TiedPumpsOfTwoTokensThatLeaveTogetherEachKeepTheirSource)
{
    startGame();
    Server_Card *first = bearToken();
    Server_Card *second = bearToken();
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    Server_Card *pumpedA = put(players[0], "Test Squirrel");
    Server_Card *pumpedB = put(players[0], "Test Squirrel");
    pumpWhile(first, pumpedA);
    pumpWhile(second, pumpedB);
    ASSERT_EQ(resolve(players[0], castOn(first, "Test Doom")), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(second, "Test Doom")), Response::RespOk);
    for (int i = 0; i < 4; ++i) {
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
    QList<quintptr> keys;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Bear") {
            keys.append(reinterpret_cast<quintptr>(card));
        }
    }
    ASSERT_EQ(keys.size(), 2);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    EXPECT_TRUE(keys.contains(game->getEotBuffs().at(0).duration.sourceKey));
    EXPECT_TRUE(keys.contains(game->getEotBuffs().at(1).duration.sourceKey));
    EXPECT_NE(game->getEotBuffs().at(0).duration.sourceKey, game->getEotBuffs().at(1).duration.sourceKey);
}

// The same for a sacrifice.
TEST_F(CombatUndoAttackBonusTest, PumpOfASacrificedCreatureComesBack)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Bear");
    ASSERT_EQ(resolve(players[0], castOn(creature, "Test Growth")), Response::RespOk);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Rite", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(creature->getPT(), "5/5");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    undoThePump();
    creature = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(creature->getPT(), "2/2");
}

// A token a spell killed is a new object once it is back, with the pump and only one of it.
TEST_F(CombatUndoAttackBonusTest, PumpOfATokenASpellKilledComesBack)
{
    startGame();
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolve(players[0], castOn(token, "Test Growth")), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(token, "Test Blast")), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getPT(), "5/5");
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    undoThePump();
    bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getPT(), "2/2");
}

// An effect names a token that dies as the attack bonus ends. The token comes back as a new object, and the effect
// watches that one.
TEST_F(CombatUndoAttackBonusTest, EffectThatNamesATokenThatDiesAsTheBonusEndsComesBack)
{
    startGame();
    Server_Card *source = put(players[0], "Test Banner");
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    const int effectId = addWatchingEffect(source, token);
    attackAndBlock(token, put(players[1], "Test Bear"));
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "3/3");
        EXPECT_EQ(watchedBy(effectId), QList<const Server_Card *>{bear});
    }
}

// The same when the damage itself kills it.
TEST_F(CombatUndoAttackBonusTest, EffectThatNamesATokenTheDamageKilledComesBack)
{
    startGame();
    Server_Card *source = put(players[0], "Test Squirrel");
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    const int effectId = addWatchingEffect(source, token);
    attackAndBlock(token, put(players[1], "Test Ogre"));
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_FALSE(effectRuns(effectId));
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "2/2");
        EXPECT_EQ(watchedBy(effectId), QList<const Server_Card *>{bear});
    }
}

// The same when a spell kills it.
TEST_F(CombatUndoAttackBonusTest, EffectThatNamesATokenASpellKilledComesBack)
{
    startGame();
    Server_Card *source = put(players[0], "Test Squirrel");
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    const int effectId = addWatchingEffect(source, token);
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[0], castOn(token, "Test Blast")), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_FALSE(effectRuns(effectId));
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        token = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(token, nullptr);
        EXPECT_EQ(watchedBy(effectId), QList<const Server_Card *>{token});
    }
}

// Two creatures share an effect and one dies as the attack bonus ends: the effect has both again.
TEST_F(CombatUndoAttackBonusTest, EffectThatWentOnWithoutTheCreatureThatDiesAsTheBonusEndsHasItAgain)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *leader = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Squirrel");
    const int effectId = addWatchingEffect(leader, leader, other);
    const QList<const Server_Card *> both{leader, other};
    attackAndBlock(leader, put(players[1], "Test Bear"));
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_EQ(watchedBy(effectId), QList<const Server_Card *>{other});
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), leader);
        EXPECT_ATTACKING_AGAIN(leader, "3/3");
        EXPECT_EQ(watchedBy(effectId), both);
    }
}

// The token is the source of an effect, which can't run again with a new object, so the undo refuses.
TEST_F(CombatUndoAttackBonusTest, DamageThatKilledTheTokenAnEffectComesFromRefuses)
{
    startGame();
    Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    addWatchingEffect(token, put(players[0], "Test Squirrel"));
    attackAndBlock(token, put(players[1], "Test Ogre"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    const QString reason = refusedUndo(players[0]);
    EXPECT_TRUE(reason.contains("ended with these deaths")) << reason.toStdString();
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
}

// Lockjaw and a Bear share an effect: it goes on for the Bear when Lockjaw dies, and has both again after the undo.
TEST_F(CombatUndoAttackBonusTest, EffectThatWentOnWithoutTheCreatureTheDamageKilledHasItAgain)
{
    startGame();
    Server_Card *leader = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Squirrel");
    const int effectId = addWatchingEffect(leader, leader, other);
    const QList<const Server_Card *> both{leader, other};
    ASSERT_EQ(watchedBy(effectId), both);
    attackAndBlock(leader, put(players[1], "Test Ogre"));
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        EXPECT_EQ(watchedBy(effectId), QList<const Server_Card *>{other});
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), leader);
        EXPECT_ATTACKING_AGAIN(leader, "2/2");
        EXPECT_EQ(watchedBy(effectId), both);
    }
}

// What a player does afterwards is taken back first, then the damage and the death together.
TEST_F(CombatUndoAttackBonusTest, NumbersTypedAfterSuchADeathAreTakenBackFirst)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    attackAndBlock(put(players[0], "Test Bear"), put(players[1], "Test Bear"));
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    const QString squirrelPt = squirrel->getPT();
    ASSERT_EQ(edit(players[0], squirrel, "3/3"), Response::RespOk);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(squirrel->getPT(), squirrelPt);
    EXPECT_EQ(onTableCalled(players[0], "Test Bear"), nullptr) << "only the typed numbers so far";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "3/3");
}

TEST_F(CombatUndoAttackBonusTest, NumbersTypedBeforeTheDamageAreKept)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(edit(players[0], bear, "4/5"), Response::RespOk);
    ASSERT_EQ(attack(bear), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "5/6");
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35);
    EXPECT_EQ(bear->getPT(), "4/5");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_ATTACKING_AGAIN(bear, "5/6");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35);
    EXPECT_EQ(bear->getPT(), "4/5");
}

TEST_F(CombatUndoAttackBonusTest, NumbersTypedAfterTheDamageAreTakenBackFirst)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(edit(players[0], bear, "7/7"), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "7/7");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "2/2");
    EXPECT_EQ(life(players[1]), 37) << "only the typed numbers so far";
    EXPECT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_ATTACKING_AGAIN(bear, "3/3");
}

// Numbers changed without an undo step of their own: the board is not as the step change left it.
TEST_F(CombatUndoAttackBonusTest, NumbersChangedOutsideTheHistoryRefuse)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    bear->setPT("7/7");
    const QString reason = refusedUndo(players[0]);
    EXPECT_TRUE(reason.contains("a player acted")) << reason.toStdString();
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(game->getActivePhase(), kMainTwo);
}

// The server can't count this bonus, so during the combat the bear only keeps the number it showed. The undo could not
// work that number out again.
TEST_F(CombatUndoAttackBonusTest, NumbersTheServerCantWorkOutInCombatRefuse)
{
    startGame();
    put(players[0], "Test Riddle");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(bear, "Test Growth")), Response::RespOk);
    ASSERT_EQ(bear->getPT(), "2/2") << "kept: the pump can't be added to an unknown number";
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    EXPECT_EQ(life(players[1]), 38);
    ASSERT_EQ(bear->getPT(), "5/5");
    const QString reason = refusedUndo(players[0]);
    EXPECT_TRUE(reason.contains("can't work out again")) << reason.toStdString();
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(bear->getPT(), "5/5");
    EXPECT_EQ(game->getActivePhase(), kMainTwo);
}

// A pump until end of turn goes with a creature that dies and comes back with it. It is the same pump: undoing the
// spell that made it takes it away again.
TEST_F(CombatUndoAttackBonusTest, CreatureThatDiesWithAPumpOfTheTurnUndoesTogetherWithTheDamage)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *attacker = put(players[0], "Test Bear");
    attackAndBlock(attacker, put(players[1], "Test Ogre"));
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Growth")), Response::RespOk);
    ASSERT_EQ(attacker->getPT(), "6/6");
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr) << "a 5/5 with 5 damage";
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "the death and the damage";
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_ATTACKING_AGAIN(bear, "6/6");
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "the pump";
    EXPECT_ATTACKING_AGAIN(bear, "3/3");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// A 2/5 until end of combat with 4 damage dies as the pump ends. It is the same as when an attack bonus ends: one undo
// takes back the damage, the death and its trigger, and the pump is there again.
TEST_F(CombatUndoAttackBonusTest, CreatureThatDiesAsItsToughnessPumpEndsUndoesTogetherWithTheDamage)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Martyr");
    attackAndBlock(attacker, put(players[1], "Test Giant"));
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Shell")), Response::RespOk);
    ASSERT_EQ(attacker->getPT(), "2/5");
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        ASSERT_EQ(onTableCalled(players[0], "Test Martyr"), nullptr) << "a 2/2 with 4 damage";
        EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "its trigger, once";
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
        const Server_Card *martyr = onTableCalled(players[0], "Test Martyr");
        ASSERT_NE(martyr, nullptr);
        EXPECT_ATTACKING_AGAIN(martyr, "2/5");
        EXPECT_EQ(game->getEotBuffs().size(), 1);
    }
}

// The attack bonus and the toughness pump end in the same step change.
TEST_F(CombatUndoAttackBonusTest, CreatureThatDiesAsItsToughnessPumpAndTheBonusEndUndoesTogetherWithTheDamage)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *attacker = put(players[0], "Test Bear");
    attackAndBlock(attacker, put(players[1], "Test Ogre"));
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Shell")), Response::RespOk);
    ASSERT_EQ(attacker->getPT(), "3/6");
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        ASSERT_EQ(game->getActivePhase(), kMainTwo);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr) << "a 2/2 with 5 damage";
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        const Server_Card *bear = onTableCalled(players[0], "Test Bear");
        ASSERT_NE(bear, nullptr);
        EXPECT_ATTACKING_AGAIN(bear, "3/6");
        EXPECT_EQ(game->getEotBuffs().size(), 1);
    }
}

// Undoing only the death keeps the combat damage in the turn's history, and the pump stays over.
TEST_F(CombatUndoAttackBonusTest, UndoingOnlyTheDeathAfterAToughnessPumpKeepsTheTurnHistory)
{
    startGame();
    put(players[0], "Test Bell");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Giant");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(attack(attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(attacker, "Test Shell")), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(blocker, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kMainTwo);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    const Server_Card *bear = onTableCalled(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getPT(), "2/2");
    EXPECT_EQ(bear->getDamage(), 4);
    EXPECT_EQ(life(players[1]), 39) << "the damage stays";
    EXPECT_EQ(game->getTurnHistory()->combatDamageTaken.value(players[1]->getPlayerId()), 1);
}

// A pump that ends with combat and the attack bonus end in the same step change.
TEST_F(CombatUndoAttackBonusTest, PumpUntilEndOfCombatComesBackToo)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[0], castOn(bear)), Response::RespOk);
    EXPECT_EQ(bear->getPT(), "6/3");
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(dealDamage(), Response::RespOk);
        EXPECT_EQ(life(players[1]), 34);
        EXPECT_EQ(bear->getPT(), "2/2");
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(life(players[1]), 40);
        EXPECT_ATTACKING_AGAIN(bear, "6/3");
    }
}

// #3641: a +0/+1 lord dies in combat, so the 1/1 it kept alive dies to the state-based actions right after, and the
// effect that remembers it ends too. One undo brings the 1/1 and the effect back; the next takes back the combat.
TEST_F(CombatUndoAttackBonusTest, EffectThatEndsWithTheCreatureTheLordKeptAliveComesBackWithTheDeaths)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *source = put(players[0], "Test Bear");
    ASSERT_NE(lord, nullptr);
    ASSERT_NE(squirrel, nullptr);
    ASSERT_NE(source, nullptr);
    const int effectId = addWatchingEffect(source, squirrel);
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *blocker = put(players[1], "Test Squirrel");
    ASSERT_NE(ogre, nullptr);
    ASSERT_NE(blocker, nullptr);
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(lord), Response::RespOk);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ogre, lord), Response::RespOk);
    ASSERT_EQ(block(blocker, squirrel), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Lord"), nullptr);
    ASSERT_EQ(onTableCalled(players[0], "Test Squirrel"), nullptr);
    EXPECT_FALSE(effectRuns(effectId));
    ASSERT_TRUE(game->hasResolveHistory());
    const ResolveRecord &sba = game->lastResolveRecord();
    EXPECT_EQ(sba.spellName, QStringLiteral("State-based actions"));
    EXPECT_GT(sba.endedEffects.size(), 0u);
    EXPECT_TRUE(game->endedEffectNoted(sba, effectId));

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    Server_Card *back = onTableCalled(players[0], "Test Squirrel");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getPT(), "1/1");
    EXPECT_EQ(back->getDamage(), 1);
    EXPECT_TRUE(effectRuns(effectId));
    EXPECT_EQ(onTableCalled(players[0], "Test Lord"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_NE(onTableCalled(players[0], "Test Lord"), nullptr);
    Server_Card *squirrelBack = onTableCalled(players[0], "Test Squirrel");
    ASSERT_NE(squirrelBack, nullptr);
    EXPECT_EQ(squirrelBack->getDamage(), 0);
    EXPECT_TRUE(effectRuns(effectId));
}

} // namespace
