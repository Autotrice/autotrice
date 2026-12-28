/** @file animate_triggers_test.cpp
 *  @brief DamageDone triggers offered when damage is dealt (TRIG-S7b): combat damage and the Damage effect.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

// (grouped suite: its RNG_Abstract *rng comes from the shared test main)

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>


namespace
{

class LowestRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"boon", "Name:Test Boon\nManaCost:1 G\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | KW$ Trample | SubAbility$ DBGrant\n"
             "SVar:DBGrant:DB$ Animate | Defined$ Targeted | Triggers$ DmgGain\n"
             "SVar:DmgGain:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
             "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever this creature deals combat "
             "damage to a player, gain 1 life.\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"dies", "Name:Test Last Gasp\nManaCost:1 G\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Creature | Triggers$ Gasp\n"
             "SVar:Gasp:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
             "Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"mark", "Name:Test Mark\nManaCost:1 G\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Creature | Triggers$ Zap\n"
             "SVar:Zap:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
             "TriggerZones$ Battlefield | Execute$ ZapPump | TriggerDescription$ Whenever this deals combat damage to "
             "a player, target creature gains flying.\n"
             "SVar:ZapPump:DB$ Pump | ValidTgts$ Creature | KW$ Flying\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Boon", "Test Boon", "Test Mark", "Test Last Gasp", "Test Ogre", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Boon", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateTriggersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"}, {"Test Ogre", "4/4"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to,
                                   int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on player 0's battlefield and declares it against player 1.
    Server_Card *attack(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage g2;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

/// A spell of @p name on player 0's stack aimed at @p target, resolved. Returns the response.
static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

TEST_F(AnimateTriggersTest, SupportCheck)
{
    using rules::ScriptAbility;
    const auto ok = [&](const char *name) {
        const auto lookup = server.library.find(name);
        return lookup && rules::checkSupport(lookup.script->faces[lookup.face]).abilities.value(0).supported;
    };
    EXPECT_TRUE(ok("Test Boon"));
    EXPECT_TRUE(ok("Test Last Gasp")) << "a granted Card.Self dies trigger is judged from the buff kept for the move";
    EXPECT_TRUE(ok("Test Mark")) << "a granted trigger whose body targets is chosen when its offer resolves";
}

TEST_F(AnimateTriggersTest, GrantedTriggerIsOfferedOnCombatDamageAndTrampleIsGranted)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    Server_Card *spell = place(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains("Trample"));
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Boon");
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), bear);
}

TEST_F(AnimateTriggersTest, GrantedTriggerEndsWithTheTurnAndOfferedNothingAfter)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    Server_Card *spell = place(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTriggersTest, UndoRemovesTheGrantAndTheCardLeavingDropsIt)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    // again, then the creature leaves
    Server_Card *spell2 = place(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell2, bear), Response::RespOk);
    Command_ResolveCard cmd2;
    cmd2.set_card_id(spell2->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd2, rc, ges2), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    game->recomputeStatics(ges2);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTriggersTest, GrantedDiesTriggerIsOfferedWhenTheCreatureDies)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Last Gasp", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Last Gasp");
    EXPECT_TRUE(game->getDepartedTriggerBuffs().isEmpty()) << "kept for one command only";
}

TEST_F(AnimateTriggersTest, GrantedDiesTriggerIsNotOfferedForAnotherCreature)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Last Gasp", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], ogre, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(AnimateTriggersTest, GrantedTriggerThatTargetsResolvesOnTheChosenCreature)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), bear);
    EXPECT_FALSE(game->eotKeywordsOf(0, ogre->getId()).contains("Flying"));
    ASSERT_EQ(aim(players[0], mine[0], ogre), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(0, ogre->getId()).contains("Flying"));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(game->eotKeywordsOf(0, ogre->getId()).contains("Flying"));
}

} // namespace
