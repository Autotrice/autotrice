/** @file train_t5b_kw_debuff_test.cpp
 *  @brief t5b-kw-debuff: a Debuff takes keywords the server reads outside its combat-keyword set (Indestructible,
 *         Hexproof, protection, banding, flanking, landwalk, a Pump's prevention) and keeps the loss with
 *         Duration$ Permanent until the permanent leaves the battlefield.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
#include "game/effect_support_damage.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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
    // Permanents with keywords the server reads outside its combat-keyword set.
    {"bulwark", "Name:Test Bulwark\nManaCost:2 W\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    {"veil", "Name:Test Veil\nManaCost:2 U\nTypes:Creature Spirit\nPT:2/2\nK:Hexproof\n"},
    {"warder", "Name:Test Warder\nManaCost:2 W\nTypes:Creature Human Cleric\nPT:2/2\nK:Protection from black\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\nK:Bands with other\n"},
    {"raider", "Name:Test Raider\nManaCost:2 R\nTypes:Creature Goblin\nPT:2/2\nK:Flanking\n"},
    {"scout", "Name:Test Scout\nManaCost:1 G\nTypes:Creature Elf Scout\nPT:1/1\nK:Landwalk:Forest\n"},
    {"sentinel", "Name:Test Sentinel\nManaCost:2 W\nTypes:Creature Human Soldier\nPT:2/2\nK:Defender\n"},
    {"knight", "Name:Test Black Knight\nManaCost:B B\nTypes:Creature Human Knight\nPT:2/2\nColors:Black\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Debuffs naming one of them.
    {"strip_guard", "Name:Test Strip Guard\nManaCost:1 W\nTypes:Instant\n"
                    "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Indestructible\n"},
    {"strip_veil", "Name:Test Strip Veil\nManaCost:1 U\nTypes:Instant\n"
                   "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Hexproof\n"},
    {"strip_ward", "Name:Test Strip Ward\nManaCost:1 U\nTypes:Instant\n"
                   "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Protection from black\n"},
    {"strip_banner", "Name:Test Strip Banner\nManaCost:1 W\nTypes:Instant\n"
                     "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Banding & Bands with other\n"},
    {"strip_flank", "Name:Test Strip Flank\nManaCost:1 R\nTypes:Instant\n"
                    "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Flanking\n"},
    {"strip_scout", "Name:Test Strip Scout\nManaCost:1 G\nTypes:Instant\n"
                    "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Landwalk:Forest\n"},
    {"lasting_loss", "Name:Test Lasting Loss\nManaCost:1 W\nTypes:Instant\n"
                     "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Defender | Duration$ Permanent\n"},
    {"ward", "Name:Test Ward\nManaCost:1 W\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | KW$ Prevent all damage that would be dealt to CARDNAME.\n"},
    {"strip_prevention", "Name:Test Strip Prevention\nManaCost:1 U\nTypes:Instant\n"
                         "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Prevent all damage that would be dealt to "
                         "CARDNAME.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bulwark", "Test Veil", "Test Warder", "Test Banner", "Test Raider", "Test Scout",
                             "Test Sentinel", "Test Black Knight", "Test Bear", "Test Strip Guard", "Test Strip Veil",
                             "Test Strip Ward", "Test Strip Banner", "Test Strip Flank", "Test Strip Scout",
                             "Test Lasting Loss", "Test Ward", "Test Strip Prevention"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT5bKwDebuffTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK) : Response::RespNameNotFound;
    }

    /// Points @p spell, already on the stack, at @p target.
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

    /// Casts @p spellName at @p target and resolves it, keeping the resolve's events in @p ges for undo.
    void castAndResolve(Server_Player *player, const QString &spellName, Server_Card *target, GameEventStorage &ges)
    {
        ASSERT_EQ(cast(player, spellName), Response::RespOk);
        Server_Card *spell = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(aim(player, spell, target), Response::RespOk);
        ASSERT_EQ(resolve(player, spell, ges), Response::RespOk);
    }

    bool hasKeyword(Server_Card *card, const char *keyword)
    {
        return combatKeywordsOf(server.library, card).contains(QString::fromLatin1(keyword));
    }
};

TEST_F(TrainT5bKwDebuffTest, IndestructibleIsLostUntilEndOfTurnAndUndoRestoresIt)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Bulwark");
    ASSERT_NE(golem, nullptr);
    EXPECT_TRUE(hasKeyword(golem, "Indestructible"));
    GameEventStorage ges;
    castAndResolve(players[0], "Test Strip Guard", golem, ges);
    EXPECT_FALSE(hasKeyword(golem, "Indestructible"));
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(hasKeyword(golem, "Indestructible"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    // Again: the loss ends with the turn.
    GameEventStorage again;
    castAndResolve(players[0], "Test Strip Guard", golem, again);
    EXPECT_FALSE(hasKeyword(golem, "Indestructible"));
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(hasKeyword(golem, "Indestructible"));
}

TEST_F(TrainT5bKwDebuffTest, HexproofIsLostSoAnOpponentCanTargetIt)
{
    startGame();
    Server_Card *veil = put(players[0], "Test Veil");
    ASSERT_NE(veil, nullptr);
    QString reason;
    EXPECT_EQ(targetKeywordVerdict(server.library, veil, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Blocked);
    GameEventStorage ges;
    castAndResolve(players[0], "Test Strip Veil", veil, ges);
    EXPECT_EQ(targetKeywordVerdict(server.library, veil, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Allowed);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(targetKeywordVerdict(server.library, veil, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Blocked);
}

TEST_F(TrainT5bKwDebuffTest, ProtectionFromBlackIsLostAndUndoRestoresIt)
{
    startGame();
    Server_Card *warder = put(players[0], "Test Warder");
    Server_Card *knight = put(players[1], "Test Black Knight");
    ASSERT_NE(warder, nullptr);
    ASSERT_NE(knight, nullptr);
    EXPECT_EQ(protectedFrom(server.library, warder, knight), rules::Match::Yes);
    GameEventStorage ges;
    castAndResolve(players[0], "Test Strip Ward", warder, ges);
    EXPECT_EQ(protectedFrom(server.library, warder, knight), rules::Match::No);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(protectedFrom(server.library, warder, knight), rules::Match::Yes);
}

TEST_F(TrainT5bKwDebuffTest, BandingAndBandsWithOtherAreLost)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner");
    ASSERT_NE(banner, nullptr);
    EXPECT_TRUE(hasKeyword(banner, "Banding"));
    EXPECT_TRUE(hasKeyword(banner, "Bands with other"));
    GameEventStorage ges;
    castAndResolve(players[0], "Test Strip Banner", banner, ges);
    EXPECT_FALSE(hasKeyword(banner, "Banding"));
    EXPECT_FALSE(hasKeyword(banner, "Bands with other"));
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(hasKeyword(banner, "Banding"));
}

TEST_F(TrainT5bKwDebuffTest, FlankingAndLandwalkAreLost)
{
    startGame();
    Server_Card *raider = put(players[0], "Test Raider");
    Server_Card *scout = put(players[0], "Test Scout");
    ASSERT_NE(raider, nullptr);
    ASSERT_NE(scout, nullptr);
    EXPECT_TRUE(hasKeyword(raider, "Flanking"));
    EXPECT_TRUE(hasKeyword(scout, "Landwalk:Forest"));
    GameEventStorage flank;
    castAndResolve(players[0], "Test Strip Flank", raider, flank);
    GameEventStorage walk;
    castAndResolve(players[0], "Test Strip Scout", scout, walk);
    EXPECT_FALSE(hasKeyword(raider, "Flanking"));
    EXPECT_FALSE(hasKeyword(scout, "Landwalk:Forest"));
}

TEST_F(TrainT5bKwDebuffTest, PermanentDurationKeepsTheLossPastTheTurnAndUndoRestoresIt)
{
    startGame();
    Server_Card *sentinel = put(players[0], "Test Sentinel");
    ASSERT_NE(sentinel, nullptr);
    EXPECT_TRUE(hasKeyword(sentinel, "Defender"));
    GameEventStorage ges;
    castAndResolve(players[0], "Test Lasting Loss", sentinel, ges);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().duration.kind, serverrules::Duration::Kind::Permanent);
    EXPECT_FALSE(hasKeyword(sentinel, "Defender"));
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(hasKeyword(sentinel, "Defender"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    // Again, and keep it: the loss survives the turn's end.
    GameEventStorage again;
    castAndResolve(players[0], "Test Lasting Loss", sentinel, again);
    game->setActivePlayer(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1) << "kept past the turn's end";
    EXPECT_FALSE(hasKeyword(sentinel, "Defender"));
}

TEST_F(TrainT5bKwDebuffTest, PermanentDurationEndsWhenThePermanentLeavesTheBattlefield)
{
    startGame();
    Server_Card *sentinel = put(players[0], "Test Sentinel");
    ASSERT_NE(sentinel, nullptr);
    GameEventStorage ges;
    castAndResolve(players[0], "Test Lasting Loss", sentinel, ges);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(moveCmd(players[0], sentinel, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(TrainT5bKwDebuffTest, RemovingAPreventionKeywordStopsPreventingAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    GameEventStorage grant;
    castAndResolve(players[0], "Test Ward", bear, grant);
    const auto prevents = [&] {
        return effectsupport::effectPreventsDamage(game, server.library, nullptr, players[1]->getPlayerId(), players[0],
                                                   bear, 2, false, nullptr);
    };
    EXPECT_TRUE(prevents());
    GameEventStorage ges;
    castAndResolve(players[0], "Test Strip Prevention", bear, ges);
    EXPECT_FALSE(prevents());
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(prevents());
}

TEST_F(TrainT5bKwDebuffTest, AutomationOffLeavesTheDebuffToThePlayers)
{
    startGame(false, false);
    Server_Card *golem = put(players[0], "Test Bulwark");
    ASSERT_NE(golem, nullptr);
    EXPECT_EQ(cast(players[0], "Test Strip Guard"), Response::RespOk);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_EQ(aim(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(hasKeyword(golem, "Indestructible"));
}

} // namespace
