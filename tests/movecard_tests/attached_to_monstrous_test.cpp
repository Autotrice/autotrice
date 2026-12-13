/** @file attached_to_monstrous_test.cpp
 *  @brief `AttachedTo <card type>` and `IsMonstrous` selector properties read from the real game state.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_keyword_statics.h"
#include "game/server_rules_support.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

class AttachedToMonstrousTest : public ::testing::Test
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

TEST_F(AttachedToMonstrousTest, FactsReadTheCurrentHostTypes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *meadow = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *onBear = put(players[0], "Test Aura", ZoneNames::TABLE);
    Server_Card *onLand = put(players[0], "Test Land Aura", ZoneNames::TABLE);
    Server_Card *loose = put(players[0], "Test Aura", ZoneNames::TABLE);
    attach(players[0], onBear, bear);
    attach(players[0], onLand, meadow);
    EXPECT_EQ(matches("Aura.AttachedTo Creature", onBear), rules::Match::Yes);
    EXPECT_EQ(matches("Aura.AttachedTo Land", onBear), rules::Match::No);
    EXPECT_EQ(matches("Aura.AttachedTo Permanent", onBear), rules::Match::Yes);
    EXPECT_EQ(matches("Aura.AttachedTo Creature", onLand), rules::Match::No);
    EXPECT_EQ(matches("Aura.AttachedTo Land", onLand), rules::Match::Yes);
    EXPECT_EQ(matches("Aura.AttachedTo Permanent", onLand), rules::Match::Yes);
    // Attached to nothing: a firm No, not Unknown.
    EXPECT_EQ(matches("Aura.AttachedTo Creature", loose), rules::Match::No);
    EXPECT_EQ(matches("Aura.AttachedTo Permanent", loose), rules::Match::No);
    // Not a monstrous creature, and a firm answer.
    EXPECT_EQ(matches("Creature.IsMonstrous", bear), rules::Match::No);
    bear->setMonstrous(true);
    EXPECT_EQ(matches("Creature.IsMonstrous", bear), rules::Match::Yes);
    // Facts that did not come from factsOf can't answer either property.
    const rules::CardFacts blank;
    EXPECT_EQ(rules::ValidSelector::parse("Aura.AttachedTo Creature").matches(blank), rules::Match::Unknown);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.IsMonstrous").matches(blank), rules::Match::Unknown);
}

TEST_F(AttachedToMonstrousTest, AMutualAttachmentDoesNotLoop)
{
    startGame();
    Server_Card *a = put(players[0], "Test Aura", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Sword", ZoneNames::TABLE);
    a->setParentCard(b);
    b->setParentCard(a);
    const rules::CardFacts fa = facts(a);
    EXPECT_TRUE(fa.attachedToTypesKnown);
    EXPECT_TRUE(fa.attachedToTypes.contains(QStringLiteral("Artifact")));
    EXPECT_EQ(matches("Aura.AttachedTo Artifact", a), rules::Match::Yes);
    EXPECT_EQ(matches("Aura.AttachedTo Creature", a), rules::Match::No);
    a->setParentCard(nullptr);
    b->setParentCard(nullptr);
}

TEST_F(AttachedToMonstrousTest, ALandAnimatedIntoACreatureIsACreatureHost)
{
    startGame();
    Server_Card *meadow = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::TABLE);
    attach(players[0], aura, meadow);
    EXPECT_EQ(matches("Aura.AttachedTo Creature", aura), rules::Match::No);
    Server_Card *spell = put(players[0], "Test Rally", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(matches("Aura.AttachedTo Creature", aura), rules::Match::Yes);
    EXPECT_EQ(matches("Aura.AttachedTo Land", aura), rules::Match::Yes);
}

TEST_F(AttachedToMonstrousTest, EndHostilitiesShapeDestroysWhatIsOnACreatureNotOnALand)
{
    startGame();
    // Indestructible bear: it survives, so only the attachments' fate shows the selector at work.
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *meadow = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *onBear = put(players[1], "Test Aura", ZoneNames::TABLE);
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    Server_Card *onLand = put(players[1], "Test Land Aura", ZoneNames::TABLE);
    attach(players[1], onBear, bear);
    attach(players[0], sword, bear);
    attach(players[1], onLand, meadow);
    Server_Card *spell = put(players[0], "Test Hostilities", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Aura"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Sword"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Land Aura"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Aura"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Sword"), 1);
}

TEST_F(AttachedToMonstrousTest, AMonstrousCreatureGetsItsKeywordAndAnotherDoesNot)
{
    startGame();
    Server_Card *monstrous = put(players[0], "Test Hydra", ZoneNames::TABLE);
    Server_Card *plain = put(players[0], "Test Hydra", ZoneNames::TABLE);
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, monstrous).keywords.isEmpty());
    monstrous->setMonstrous(true);
    const GrantedKeywords got = grantedKeywordsOf(game, server.library, monstrous);
    EXPECT_EQ(got.keywords, (QStringList{"Trample"}));
    EXPECT_FALSE(got.unknown);
    const GrantedKeywords other = grantedKeywordsOf(game, server.library, plain);
    EXPECT_TRUE(other.keywords.isEmpty());
    EXPECT_FALSE(other.unknown);
}

} // namespace
