/** @file note_sacrifice_test.cpp
 *  @brief serverrules::noteSacrifice and its halves record last-known facts of a sacrificed permanent; a face-down
 *         one (CR 708.2a) is recorded as its public nameless 2/2 Creature, mana value 0.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    // End Hostilities shape: every creature and every permanent attached to a creature.
    {"wrath", "Name:Test Hostilities\nManaCost:3 W W\nTypes:Sorcery\n"
              "A:SP$ DestroyAll | ValidCards$ Creature,Permanent.AttachedTo Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Indestructible\n"},
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"landaura", "Name:Test Land Aura\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Land\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    // Animates every land you control into a creature for good (a land that is a creature is a creature host).
    {"rally", "Name:Test Rally\nManaCost:2 G\nTypes:Sorcery\nA:SP$ AnimateAll | ValidCards$ Land.YouCtrl | Power$ 2 | "
              "Toughness$ 2 | Types$ Creature | Duration$ Permanent\n"},
    // Monstrosity-shaped static: the keyword comes only once the creature has become monstrous.
    {"hydra", "Name:Test Hydra\nManaCost:3 G\nTypes:Creature Hydra\nPT:3/3\nK:Monstrosity:3:2 G\n"
              "S:Mode$ Continuous | Affected$ Card.IsMonstrous | AffectedDefined$ Self | AddKeyword$ Trample\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hostilities", "Test Bear", "Test Aura", "Test Land Aura", "Test Sword", "Test Rally",
                             "Test Hydra", "Test Meadow"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class NoteSacrificeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from the library to @p zoneName.
    static Server_Card *put(Server_Player *player, const QString &name, const QString &zoneName)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *target = player->getZones().value(zoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
                return target->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    rules::CardFacts facts(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true);
    }

    rules::Match matches(const QString &selector, const Server_Card *card)
    {
        const rules::ValidSelector parsed = rules::ValidSelector::parse(selector);
        EXPECT_TRUE(parsed.isSupported()) << selector.toStdString();
        return parsed.matches(facts(card));
    }

    static int count(Server_Player *player, const QString &zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

rules::CardFacts lastSacrificed(Server_Game *game)
{
    return game->getTurnHistory()->sacrifices.last().facts;
}

TEST_F(NoteSacrificeTest, FaceUpPermanentKeepsItsFacts)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    serverrules::noteSacrifice(game, players[0], bear);
    ASSERT_EQ(game->getTurnHistory()->sacrifices.size(), 1);
    const rules::CardFacts facts = lastSacrificed(game);
    EXPECT_TRUE(facts.typesKnown);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature")));
    EXPECT_TRUE(facts.cmcKnown);
}

TEST_F(NoteSacrificeTest, FaceDownPermanentIsItsPublicTwoByTwoCreature)
{
    startGame();
    Server_Card *meadow = put(players[0], "Test Meadow", ZoneNames::TABLE);
    meadow->setFaceDown(true);
    serverrules::noteSacrifice(game, players[0], meadow);
    ASSERT_EQ(game->getTurnHistory()->sacrifices.size(), 1);
    const rules::CardFacts facts = lastSacrificed(game);
    // CR 708.2a: a nameless Creature with mana value 0, not the hidden Land face.
    EXPECT_TRUE(facts.typesKnown);
    EXPECT_EQ(facts.types, QStringList{QStringLiteral("Creature")});
    EXPECT_TRUE(facts.cmcKnown);
    EXPECT_EQ(facts.cmc, 0);
    EXPECT_FALSE(facts.nameKnown);
    const rules::ValidSelector creature = rules::ValidSelector::parse("Creature");
    EXPECT_EQ(game->getTurnHistory()->countSacrifices(creature, players[0]->getPlayerId()).value_or(-1), 1);
    const rules::ValidSelector land = rules::ValidSelector::parse("Land");
    EXPECT_EQ(game->getTurnHistory()->countSacrifices(land, players[0]->getPlayerId()).value_or(-1), 0);
}

TEST_F(NoteSacrificeTest, HistoryHalfWithCapturedFactsRecordsThem)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setFaceDown(true);
    const rules::CardFacts captured = serverrules::sacrificedFactsOf(server.library, bear);
    EXPECT_TRUE(captured.typesKnown);
    EXPECT_EQ(captured.types, QStringList{QStringLiteral("Creature")});
    serverrules::noteSacrificeEvent(game, players[0], bear);
    EXPECT_TRUE(game->getTurnHistory()->sacrifices.isEmpty()); // the event half records no history
    serverrules::noteSacrificeHistory(game, server.library, players[0], players[0], bear, &captured);
    ASSERT_EQ(game->getTurnHistory()->sacrifices.size(), 1);
    EXPECT_EQ(lastSacrificed(game).types, QStringList{QStringLiteral("Creature")});
    EXPECT_EQ(game->getTurnHistory()->sacrifices.last().ownerId, players[0]->getPlayerId());
}

} // namespace
