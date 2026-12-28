/** @file attached_by_static_test.cpp
 *  @brief ATTACHED-BY-STATIC: `EquippedBy` / `EnchantedBy` in a static Affected$ and in an effect count, with real
 *         Bravado (static pump) and Blade of the Bloodchief (PutCounter) scripts; skipped when FORGE_CARDSFOLDER is unset.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"vamp", "Name:Test Vampire\nManaCost:1 B\nTypes:Creature Vampire\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"attached_pump", "Name:Test Attached Pump\nManaCost:1 G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                      "S:Mode$ Continuous | AffectedDefined$ AttachedBy Self | Affected$ Creature | AddPower$ 2 | "
                      "AddToughness$ 2 | AddKeyword$ Flying\n"},
    {"attached_set", "Name:Test Attached Set\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                     "S:Mode$ Continuous | AffectedDefined$ AttachedBy Self | SetPower$ 5 | SetToughness$ 5\n"},
    {"attached_strip", "Name:Test Attached Strip\nManaCost:2 B\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                       "S:Mode$ Continuous | AffectedDefined$ AttachedBy Self | RemoveAllAbilities$ True\n"},
    {"attached_type",
     "Name:Test Attached Type\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Permanent\n"
     "S:Mode$ Continuous | AffectedDefined$ AttachedBy Self | Affected$ Permanent | AddType$ Zombie\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER); the tests skip when it is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Vampire", "main");
        deck.addCard("Test Attached Pump", "main");
        deck.addCard("Test Attached Set", "main");
        deck.addCard("Test Attached Strip", "main");
        deck.addCard("Test Attached Type", "main");
    }
    if (!realScript("b/bravado.txt").isEmpty()) {
        deck.addCard("Bravado", "main");
        deck.addCard("Blade of the Bloodchief", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachedByStaticTest : public ::testing::Test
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
        for (const char *file : {"b/bravado.txt", "b/blade_of_the_bloodchief.txt"}) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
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

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    Response::ResponseCode attach(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdAttachCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

#define NEED_FORGE()                                                                                                       if (realScript("b/bravado.txt").isEmpty()) {                                                                               GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                       }

static int counters(const Server_Card *card)
{
    int total = 0;
    for (int value : card->getCounters()) {
        total += value;
    }
    return total;
}

TEST_F(AttachedByStaticTest, BravadoPumpsOnlyTheEnchantedCreatureByTheOthers)
{
    NEED_FORGE();
    startGame();
    Server_Card *aura = place(players[0], "Bravado", ZoneNames::TABLE);
    Server_Card *enchanted = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], aura, enchanted), Response::RespOk);
    recompute();
    EXPECT_EQ(enchanted->getPT(), QString("4/4")) << "+1/+1 for each of the other two creatures";
    EXPECT_NE(other->getPT(), QString("4/4")) << "an unenchanted creature is not affected";
    ASSERT_EQ(moveCmd(players[0], aura, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    recompute();
    EXPECT_NE(enchanted->getPT(), QString("4/4")) << "the pump ends with the aura";
}

TEST_F(AttachedByStaticTest, BladeCountsTheEquippedCreatureWhenItIsAVampire)
{
    NEED_FORGE();
    startGame();
    Server_Card *blade = place(players[0], "Blade of the Bloodchief", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *victim = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], blade, bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], victim, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    GameEventStorage ges;
    Command_ResolveCard resolve;
    resolve.set_card_id(mine[0]->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    EXPECT_EQ(counters(bear), 1) << "equipped creature is not a Vampire";
    Command_UndoResolve undo;
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges2), Response::RespOk);
    EXPECT_EQ(counters(bear), 0) << "undo takes the counter back";
}

TEST_F(AttachedByStaticTest, BladeOnAVampireAddsTwo)
{
    NEED_FORGE();
    startGame();
    Server_Card *blade = place(players[0], "Blade of the Bloodchief", ZoneNames::TABLE);
    Server_Card *vampire = place(players[0], "Test Vampire", ZoneNames::TABLE);
    Server_Card *victim = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], blade, vampire), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], victim, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    GameEventStorage ges;
    Command_ResolveCard resolve;
    resolve.set_card_id(mine[0]->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    EXPECT_EQ(counters(vampire), 2);
    Command_UndoResolve undo;
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges2), Response::RespOk);
    EXPECT_EQ(counters(vampire), 0);
}

/// R5c: `AffectedDefined$ AttachedBy Self` is the card the source is attached to, in P/T, keyword and lose-ability
/// readers alike. Made-up scripts, so this does not need the Forge checkout.
TEST_F(AttachedByStaticTest, AttachedBySelfPumpsItsHostOnly)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Attached Pump", ZoneNames::TABLE);
    ASSERT_TRUE(bear && other && aura);
    ASSERT_EQ(attach(players[0], aura, bear), Response::RespOk);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("4/4"));
    EXPECT_EQ(other->getPT(), QString("2/2")) << "an unattached creature is not affected";
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Flying"));
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, other).keywords.contains("Flying"));
    ASSERT_EQ(moveCmd(players[0], aura, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2")) << "the pump ends with the aura";
}

TEST_F(AttachedByStaticTest, AttachedBySelfSetsBasePtBeforeCounters)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Attached Set", ZoneNames::TABLE);
    ASSERT_TRUE(bear && aura);
    ASSERT_EQ(attach(players[0], aura, bear), Response::RespOk);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("5/5"));
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("+1/+1"), 1));
    recompute();
    EXPECT_EQ(bear->getPT(), QString("6/6")) << "the layer-7b set runs before the counter";
}

TEST_F(AttachedByStaticTest, AttachedBySelfRemovesTheHostsAbilities)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Attached Strip", ZoneNames::TABLE);
    ASSERT_TRUE(bear && other && aura);
    ASSERT_EQ(attach(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(abilityLossOf(game, server.library, bear).kind, AbilityLossKind::Lost);
    EXPECT_EQ(abilityLossOf(game, server.library, other).kind, AbilityLossKind::None);
}

TEST_F(AttachedByStaticTest, AttachedBySelfGrantsItsHostAType)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Attached Type", ZoneNames::TABLE);
    ASSERT_TRUE(bear && other && aura);
    ASSERT_EQ(attach(players[0], aura, bear), Response::RespOk);
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, bear).contains("Zombie"));
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, other).contains("Zombie"));
}

} // namespace
