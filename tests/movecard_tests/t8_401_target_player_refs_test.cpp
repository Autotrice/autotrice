/** @file t8_401_target_player_refs_test.cpp
 *  @brief Target legality (`ValidTgts$`) fills the player references the selector reads: `ControlledBy
 *         NextOpponentToYourLeft`, `ControlledBy ChoosingPlayer` and `ControlledBy DelayTriggerRemembered`, with three
 *         real players and an offered trigger that remembers a player.
 *  @ingroup Tests
 */

#include "game/effect_support_board_eval.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const auto &[path, text] : kScripts) {
        const QString name = QString::fromUtf8(text).section(QLatin1Char('\n'), 0, 0).mid(5);
        if (name != QLatin1String("Test Bear")) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TargetPlayerRefTest : public ::testing::Test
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
};

rules::Match judge(const QString &selector, rules::CardFacts facts)
{
    const rules::ValidSelector spec = rules::ValidSelector::parse(selector);
    EXPECT_TRUE(spec.isSupported());
    return spec.matches(facts);
}

} // namespace

TEST_F(TargetPlayerRefTest, NextOpponentToYourLeftIsTheSeatAfterTheCaster)
{
    startGame();
    const QList<Server_Player *> all{players[0], players[1], players[2]};
    for (int caster = 0; caster < 3; ++caster) {
        const int left = (caster + 1) % 3;
        for (int owner = 0; owner < 3; ++owner) {
            rules::CardFacts facts;
            facts.typesKnown = true;
            facts.types = {QStringLiteral("Creature")};
            effectsupport::applyTargetPlayerRefFacts(facts, game, all, players[caster], nullptr, players[owner]);
            EXPECT_EQ(judge(QStringLiteral("Creature.ControlledBy NextOpponentToYourLeft"), facts),
                      owner == left ? rules::Match::Yes : rules::Match::No)
                << caster << "/" << owner;
        }
    }
}

TEST_F(TargetPlayerRefTest, NextOpponentToYourLeftFollowsReseatedSeatOrder)
{
    startGame();
    const QList<Server_Player *> all{players[0], players[1], players[2]};
    // Seats 2, 1, 0: the seat after player 0 is player 2, not the next player id.
    game->reorderPlayerSeats({QStringLiteral("C"), QStringLiteral("B"), QStringLiteral("A")});
    ASSERT_EQ(game->getSeatOrder(),
              (QList<int>{players[2]->getPlayerId(), players[1]->getPlayerId(), players[0]->getPlayerId()}));
    EXPECT_EQ(effectsupport::nextOpponentLeftOf(game, all, players[0]), players[2]->getPlayerId());
    EXPECT_EQ(effectsupport::nextOpponentLeftOf(game, all, players[2]), players[1]->getPlayerId());
    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    effectsupport::applyTargetPlayerRefFacts(facts, game, all, players[0], nullptr, players[2]);
    EXPECT_EQ(judge(QStringLiteral("Creature.ControlledBy NextOpponentToYourLeft"), facts), rules::Match::Yes);
    rules::CardFacts wrong;
    wrong.typesKnown = true;
    wrong.types = {QStringLiteral("Creature")};
    effectsupport::applyTargetPlayerRefFacts(wrong, game, all, players[0], nullptr, players[1]);
    EXPECT_EQ(judge(QStringLiteral("Creature.ControlledBy NextOpponentToYourLeft"), wrong), rules::Match::No);
}

TEST_F(TargetPlayerRefTest, ChoosingPlayerIsNotAssumedToBeTheCaster)
{
    startGame();
    const QList<Server_Player *> all{players[0], players[1], players[2]};
    // The chooser may be an opponent (Fatal Lore, Misfortune: Chooser$ Opponent); the server doesn't track who chose,
    // so the reference stays unanswerable instead of reading the caster.
    for (Server_Player *controller : {players[1], players[2]}) {
        rules::CardFacts facts;
        facts.typesKnown = true;
        facts.types = {QStringLiteral("Creature")};
        effectsupport::applyTargetPlayerRefFacts(facts, game, all, players[1], nullptr, controller);
        EXPECT_EQ(facts.choosingPlayerId, -1);
        EXPECT_EQ(judge(QStringLiteral("Creature.ControlledBy ChoosingPlayer"), facts), rules::Match::Unknown);
    }
}

TEST_F(TargetPlayerRefTest, DelayTriggerRememberedReadsTheOffersPlayers)
{
    startGame();
    const QList<Server_Player *> all{players[0], players[1], players[2]};
    Server_Card *offer = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    ASSERT_NE(offer, nullptr);
    const QString sel = QStringLiteral("Creature.ControlledBy DelayTriggerRemembered");
    auto creature = [] {
        rules::CardFacts facts;
        facts.typesKnown = true;
        facts.types = {QStringLiteral("Creature")};
        return facts;
    };
    // No remembered set on the offer: unknown, never a guess.
    rules::CardFacts none = creature();
    effectsupport::applyTargetPlayerRefFacts(none, game, all, players[0], offer, players[2]);
    EXPECT_EQ(judge(sel, none), rules::Match::Unknown);
    offer->setRemembered({}, {players[2]->getPlayerId()}, true);
    rules::CardFacts yes = creature();
    effectsupport::applyTargetPlayerRefFacts(yes, game, all, players[0], offer, players[2]);
    EXPECT_EQ(judge(sel, yes), rules::Match::Yes);
    rules::CardFacts no = creature();
    effectsupport::applyTargetPlayerRefFacts(no, game, all, players[0], offer, players[1]);
    EXPECT_EQ(judge(sel, no), rules::Match::No);
}
