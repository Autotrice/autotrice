/** @file multi_target_slots_test.cpp
 *  @brief MULTI-TARGET-SLOTS: Response_ValidTargets.slots for chained multi-link spells,
 *         TargetUnique$ marking, cast-mode-chosen SP$ Charm spells, unsupported tail links,
 *         single-link mirroring, and eval-cache parity.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kChainedTwoLink =
    "Name:Two Link Test\nManaCost:1 R\nTypes:Instant\n"
    "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBBurn\n"
    "SVar:DBBurn:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 2\n";
const char *kUniqueThreeLink =
    "Name:Unique Link Test\nManaCost:2 G\nTypes:Sorcery\n"
    "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBSecond\n"
    "SVar:DBSecond:DB$ Destroy | ValidTgts$ Creature | TargetUnique$ True | SubAbility$ DBThird\n"
    "SVar:DBThird:DB$ LoseLife | ValidTgts$ Opponent | LifeAmount$ 1\n";
const char *kModalSpell =
    "Name:Modal Slots Test\nManaCost:2 W\nTypes:Instant\n"
    "A:SP$ Charm | MinCharmNum$ 1 | CharmNum$ 2 | Choices$ DBPlayer,DBCreature\n"
    "SVar:DBPlayer:DB$ TargetOnly | ValidTgts$ Player | SubAbility$ DBGain\n"
    "SVar:DBGain:DB$ GainLife | LifeAmount$ 2\n"
    "SVar:DBCreature:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n";
const char *kUnsupportedTail =
    "Name:Unsupported Tail Test\nManaCost:1 B\nTypes:Sorcery\n"
    "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBBad\n"
    "SVar:DBBad:DB$ Destroy | ValidTgts$ Creature.powerEQ999nonsense\n";
const char *kSingleWithWard =
    "Name:Single Ward Query\nManaCost:B\nTypes:Instant\n"
    "A:SP$ Destroy | ValidTgts$ Creature\n";
const char *kWardBear =
    "Name:Ward Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Two Link Test", "Unique Link Test", "Modal Slots Test", "Unsupported Tail Test",
                             "Single Ward Query", "Ward Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MultiTargetSlotsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("twolink", kChainedTwoLink);
        server.library.addScript("unique", kUniqueThreeLink);
        server.library.addScript("modal", kModalSpell);
        server.library.addScript("badtail", kUnsupportedTail);
        server.library.addScript("single", kSingleWithWard);
        server.library.addScript("wardbear", kWardBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        serverrules::setEvalCacheEnabledForTest(true);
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
                          .automateCardEffects = true};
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response_ValidTargets query(Server_Player *caster, const Server_Card *spell)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
        const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        EXPECT_NE(re, nullptr);
        return re ? *re : Response_ValidTargets{};
    }
};

TEST_F(MultiTargetSlotsTest, ChainedTwoLinkReturnsBothSlotsAndMirrorsFirst)
{
    startGame();
    Server_Card *bear = put(players[1], "Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Two Link Test", ZoneNames::STACK);

    const Response_ValidTargets res = query(players[0], spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    ASSERT_EQ(res.target_slots_size(), 2);

    // Slot 0: Creature
    EXPECT_EQ(res.target_slots(0).legal_cards_size(), 1);
    EXPECT_EQ(res.target_slots(0).legal_cards(0).card_id(), bear->getId());
    ASSERT_EQ(res.target_slots(0).legal_cards(0).ward_costs_size(), 1);
    EXPECT_EQ(res.target_slots(0).legal_cards(0).ward_costs(0), "{2}");
    EXPECT_EQ(res.target_slots(0).legal_player_ids_size(), 0);
    EXPECT_NE(res.target_slots(0).prompt_text().find("creature"), std::string::npos);

    // Slot 1: Player
    EXPECT_EQ(res.target_slots(1).legal_cards_size(), 0);
    EXPECT_EQ(res.target_slots(1).legal_player_ids_size(), 3);
    EXPECT_NE(res.target_slots(1).prompt_text().find("player"), std::string::npos);

    // Top-level fields mirror slot 0 for backwards compatibility.
    EXPECT_EQ(res.legal_cards_size(), res.target_slots(0).legal_cards_size());
    EXPECT_EQ(res.legal_player_ids_size(), 0);
    EXPECT_EQ(res.prompt_text(), res.target_slots(0).prompt_text());
}

TEST_F(MultiTargetSlotsTest, TargetUniqueFlagMarksSubsequentSlot)
{
    startGame();
    put(players[1], "Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Unique Link Test", ZoneNames::STACK);

    const Response_ValidTargets res = query(players[0], spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    ASSERT_EQ(res.target_slots_size(), 3);
    EXPECT_FALSE(res.target_slots(0).target_unique());
    EXPECT_TRUE(res.target_slots(1).target_unique());
    EXPECT_FALSE(res.target_slots(2).target_unique());
    EXPECT_EQ(res.target_slots(2).legal_player_ids_size(), 2); // opponents only
}

TEST_F(MultiTargetSlotsTest, ModalCharmExpandsCastChosenModesInOrder)
{
    startGame();
    put(players[1], "Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Modal Slots Test", ZoneNames::STACK);
    spell->setCastModes({QStringLiteral("DBPlayer"), QStringLiteral("DBCreature")});

    const Response_ValidTargets both = query(players[0], spell);
    ASSERT_EQ(both.status(), Response_ValidTargets::OK) << both.reason();
    ASSERT_EQ(both.target_slots_size(), 2);
    EXPECT_EQ(both.target_slots(0).legal_player_ids_size(), 3);
    EXPECT_EQ(both.target_slots(1).legal_cards_size(), 1);

    // Single chosen mode yields only that mode's slot.
    spell->setCastModes({QStringLiteral("DBCreature")});
    const Response_ValidTargets one = query(players[0], spell);
    ASSERT_EQ(one.status(), Response_ValidTargets::OK) << one.reason();
    ASSERT_EQ(one.target_slots_size(), 1);
    EXPECT_EQ(one.target_slots(0).legal_cards_size(), 1);
    EXPECT_EQ(one.target_slots(0).legal_player_ids_size(), 0);
}

TEST_F(MultiTargetSlotsTest, UnsupportedTailLinkReturnsUnsupported)
{
    startGame();
    put(players[1], "Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Unsupported Tail Test", ZoneNames::STACK);

    const Response_ValidTargets res = query(players[0], spell);
    EXPECT_EQ(res.status(), Response_ValidTargets::UNSUPPORTED);
    EXPECT_EQ(res.target_slots_size(), 0);
}

TEST_F(MultiTargetSlotsTest, SingleLinkMatchesTopLevelAndEvalCacheParity)
{
    startGame();
    put(players[1], "Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Single Ward Query", ZoneNames::STACK);

    serverrules::setEvalCacheEnabledForTest(true);
    const Response_ValidTargets cached = query(players[0], spell);
    serverrules::setEvalCacheEnabledForTest(false);
    const Response_ValidTargets uncached = query(players[0], spell);

    ASSERT_EQ(cached.status(), Response_ValidTargets::OK);
    ASSERT_EQ(cached.target_slots_size(), 1);
    EXPECT_EQ(cached.target_slots(0).legal_cards_size(), cached.legal_cards_size());
    EXPECT_EQ(cached.target_slots(0).prompt_text(), cached.prompt_text());
    ASSERT_EQ(uncached.target_slots_size(), cached.target_slots_size());
    EXPECT_EQ(uncached.target_slots(0).legal_cards_size(), cached.target_slots(0).legal_cards_size());
    EXPECT_EQ(uncached.target_slots(0).prompt_text(), cached.target_slots(0).prompt_text());
}

} // namespace
