/** @file t8_950b_animate_remove_enchant_test.cpp
 *  @brief An Animate's `RemoveKeywords$ Enchant:<selector>` takes a printed enchant restriction off an Aura, and the
 *         unattached-Aura SBA judges the effective list (Animate Dead, Dance of the Dead). Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"grave", "Name:Test Grave Aura\nManaCost:1 B\nTypes:Enchantment Aura\n"
              "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"},
    {"plain", "Name:Test Plain Aura\nManaCost:1 B\nTypes:Enchantment Aura\n"},
    {"swap", "Name:Test Swap\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Enchantment.Aura | Keywords$ Enchant:Creature | "
             "RemoveKeywords$ Enchant:Creature.inZoneGraveyard:creature card in a graveyard | Duration$ Permanent\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard(i % 4 == 0   ? "Test Bear"
                     : i % 4 == 1 ? "Test Grave Aura"
                     : i % 4 == 2 ? "Test Plain Aura"
                                  : "Test Swap",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8950bTest : public ::testing::Test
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

    static Response::ResponseCode attachCard(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdAttachCard(cmd, rc, ges);
    }

    int unattachedAuras()
    {
        int n = 0;
        for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
            n += finding.kind == SbaFinding::UnattachedAura ? 1 : 0;
        }
        return n;
    }

    /// Resolves Test Swap at @p aura.
    void swap(Server_Card *aura)
    {
        Server_Card *spell = put(players[0], "Test Swap", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, aura), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }
};

} // namespace

TEST(T8950bSpec, RemoveKeywordsEnchantIsReadNotRefused)
{
    const QString line = QStringLiteral(
        "DB$ Animate | Defined$ Self | Keywords$ Enchant:Creature.IsRemembered:creature put onto the battlefield with "
        "CARDNAME | RemoveKeywords$ Enchant:Creature.inZoneGraveyard:creature card in a graveyard | Duration$ "
        "Permanent");
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(rules::ScriptAbility::parse(line), {});
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.removeEnchantKeywords,
              QStringList{QStringLiteral("Enchant:Creature.inZoneGraveyard:creature card in a graveyard")});
    EXPECT_TRUE(spec.removeKeywords.isEmpty());
}

TEST(T8950bSpec, AnUnreadableEnchantSelectorStaysManual)
{
    const rules::AnimateSpec spec =
        rules::AnimateSpec::parse(rules::ScriptAbility::parse(QStringLiteral(
                                      "DB$ Animate | Defined$ Self | RemoveKeywords$ Enchant:Creature.Zorp")),
                                  {});
    EXPECT_FALSE(spec.isSupported());
}

TEST_F(T8950bTest, APrintedGraveyardEnchantOnABattlefieldHostIsIllegal)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Grave Aura");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCard(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(unattachedAuras(), 1);
    // #4185: attached by hand (Animate Dead's trigger was left to the players), so it is reported and stays.
    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    EXPECT_EQ(aura->getParentCard(), bear);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(aura->getId()), aura);
}

TEST_F(T8950bTest, TheAnimateSwapKeepsTheAuraAndItsBuffDropsWhenItLeaves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Grave Aura");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCard(players[0], aura, bear), Response::RespOk);
    swap(aura);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().removeEnchantKeywords,
              QStringList{QStringLiteral("Enchant:Creature.inZoneGraveyard:creature card in a graveyard")});
    EXPECT_EQ(serverrules::effectiveEnchantKeywords(game, aura, serverrules::faceOf(server.library, aura)),
              QStringList{QStringLiteral("Enchant:Creature")});
    EXPECT_EQ(unattachedAuras(), 0);
    {
        GameEventStorage ges;
        runAdvisorySbas(game, server.library, ges, false);
    }
    EXPECT_EQ(aura->getParentCard(), bear);

    // The Aura leaves and comes back: the buff is gone and the printed Enchant applies again.
    Server_Card *back = nullptr;
    {
        Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
        Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
        CardToMove move;
        move.set_card_id(aura->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);
    }
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    back = put(players[0], "Test Grave Aura");
    ASSERT_NE(back, nullptr);
    ASSERT_EQ(attachCard(players[0], back, bear), Response::RespOk);
    EXPECT_EQ(unattachedAuras(), 1);
}

TEST_F(T8950bTest, AnAuraWithNoPrintedEnchantIsUnchanged)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Plain Aura");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCard(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(unattachedAuras(), 0);
}
