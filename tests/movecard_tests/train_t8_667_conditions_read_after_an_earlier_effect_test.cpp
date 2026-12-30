/** @file train_t8_667_conditions_read_after_an_earlier_effect_test.cpp
 *  @brief t8-667: a gate on a count the earlier links change is read when its step runs, and a later link that
 *         moves only what the gated link remembered does nothing when the gate fails. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effects/guarded_effect.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Jace's shape: the gate reads the graveyard after the mill, and the return only moves what the exile remembered.
    {"prodigy", "Name:Test Prodigy\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:0/2\n"
                "A:AB$ Mill | Cost$ T | NumCards$ 2 | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
                "ConditionCheckSVar$ X | ConditionSVarCompare$ GE5 | SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                "Transformed$ True | ForgetOtherRemembered$ True | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:Count$ValidGraveyard Card.YouOwn\n"
                "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
                "Name:Test Prodigy Unbound\nManaCost:no cost\nTypes:Legendary Creature Wizard\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Prodigy", "main");
    return deck.writeToString_Native().toStdString();
}

class ReadAfterEarlierEffectTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to)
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
                game->offerTriggers(ges);
                game->recomputeStatics(ges);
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

    static int count(Server_Player *player, const char *zone)
    {
        return static_cast<int>(player->getZones().value(zone)->getCards().size());
    }

    static Response::ResponseCode
    activate(Server_Player *player, Server_Card *source, int abilityIndex = 0, const char *zone = ZoneNames::TABLE)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_zone(zone);
        cmd.set_ability_index(abilityIndex);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    /// Resolves the ability the player just put on the stack.
    static Response::ResponseCode resolveTop(Server_Player *player)
    {
        Server_Card *token = player->getZones().value(ZoneNames::STACK)->getCards().last();
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }
};

} // namespace

// The gate reads the graveyard after the mill, when the step runs. Under five cards the source stays where it is;
// at five or more it goes to exile and comes back, and the return does nothing when the gate fails.
TEST_F(ReadAfterEarlierEffectTest, TheSourceStaysWhenTheGraveyardIsTooSmallAfterTheEarlierEffect)
{
    startGame();
    Server_Card *card = put(players[0], "Test Prodigy", ZoneNames::TABLE);
    for (int i = 0; i < 2; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    card->setTapped(true); // the ability costs {T}; activate() does not pay it
    ASSERT_EQ(activate(players[0], card), Response::RespOk);
    ASSERT_EQ(resolveTop(players[0]), Response::RespOk);
    EXPECT_TRUE(card->getTapped()) << "it never left, so it is not untapped";
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 4) << "two milled onto two";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 1);
    // The return tail is skipped with the exile: it must not re-enter the source (which would untap it).
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first(), card);
}

TEST_F(ReadAfterEarlierEffectTest, TheSourceIsBackOnTheBattlefieldWhenTheMillFillsTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], "Test Prodigy", ZoneNames::TABLE);
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    ASSERT_EQ(activate(players[0], card), Response::RespOk);
    ASSERT_EQ(resolveTop(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 5);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0) << "it came back";
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 1);
    Server_Card *back = players[0]->getZones().value(ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(back->getActiveFace(), QStringLiteral("Test Prodigy Unbound")) << "it came back transformed";
}

TEST_F(ReadAfterEarlierEffectTest, UndoPutsTheTransformedReturnBackAsItWas)
{
    startGame();
    put(players[0], "Test Prodigy", ZoneNames::TABLE);
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    Server_Card *source = players[0]->getZones().value(ZoneNames::TABLE)->getCards().first();
    ASSERT_EQ(activate(players[0], source), Response::RespOk);
    ASSERT_EQ(resolveTop(players[0]), Response::RespOk);
    Command_UndoResolve cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 3) << "the mill is undone too";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 1);
    Server_Card *front = players[0]->getZones().value(ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(front->getName(), QStringLiteral("Test Prodigy"));
    EXPECT_TRUE(front->getActiveFace().isEmpty());
}

// A guarded link of its own between the exile and the return does not hide the exile from the return: the return still
// runs under the exile's verdict.
TEST(RememberedTailGuard, AGuardedLinkBetweenTheExileAndTheReturnLeavesTheReturnATailOfTheExile)
{
    const QList<rules::ScriptAbility> links = {
        rules::ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                   "RememberChanged$ True | ConditionCheckSVar$ X | "
                                                   "ConditionSVarCompare$ GE5")),
        rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1 | "
                                                   "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1")),
        rules::ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                   "Destination$ Battlefield"))};
    EXPECT_TRUE(guardedeffect::standsAlone(links.at(1)));
    EXPECT_TRUE(guardedeffect::rememberedTailOf(links, 0, 2));
    EXPECT_FALSE(guardedeffect::rememberedTailOf(links, 1, 2));
}

// The remembering exile may be guarded when only its return reads the memory. A count of the damage the source dealt
// is guarded after a plain DealDamage, whose damage the guard adds, but not after damage the resolve doesn't tally.
TEST(RememberedTailGuard, ADamageCountIsGuardedOnlyAfterDamageTheResolveTallies)
{
    QList<rules::ScriptAbility> links = {
        rules::ScriptAbility::parse(QStringLiteral("DB$ DealDamage | Defined$ You | NumDmg$ 1")),
        rules::ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                   "RememberChanged$ True | ConditionCheckSVar$ X | "
                                                   "ConditionSVarCompare$ GE3")),
        rules::ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                   "Destination$ Battlefield"))};
    const QMap<QString, QString> damage = {{"X", "Count$TotalDamageDoneByThisTurn"}};
    const QMap<QString, QString> graveyard = {{"X", "Count$ValidGraveyard Card.YouOwn"}};
    EXPECT_TRUE(guardedeffect::laterLinksAgree(links, 1, &damage));
    EXPECT_TRUE(guardedeffect::laterLinksAgree(links, 1, &graveyard));
    links[0] = rules::ScriptAbility::parse(QStringLiteral("DB$ DamageAll | ValidCards$ Creature | NumDmg$ 1"));
    EXPECT_FALSE(guardedeffect::laterLinksAgree(links, 1, &damage));
    EXPECT_TRUE(guardedeffect::laterLinksAgree(links, 1, &graveyard));
}
