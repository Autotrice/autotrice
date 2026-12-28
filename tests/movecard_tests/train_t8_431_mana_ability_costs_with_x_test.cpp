/** @file train_t8_431_mana_ability_costs_with_x_test.cpp
 *  @brief t8-431: a mana ability whose cost taps X permanents (`tapXType<X/Valid>`) and adds that same X mana
 *         (`Amount$ X` with `SVar:X:Count$xPaid`). The picks the player sends are X: every one is tapped, X mana of
 *         the chosen colours is added, and undo puts all of it back. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    // The blocked card's shape: {T}, pay 2 life, tap X tokens: add X mana in any combination of colours.
    {"bloom", "Name:Test Bloom\nManaCost:2 G\nTypes:Legendary Creature Druid\nPT:3/5\n"
              "A:AB$ Mana | Cost$ T PayLife<2> tapXType<X/Creature> | Produced$ Combo Any | Amount$ X | "
              "SpellDescription$ Add X mana in any combination of colors.\nSVar:X:Count$xPaid\n"},
    // The exact real-card line (Hazel of the Rootbloom): tokens, not creatures, are tapped.
    {"bloomtoken", "Name:Test Bloom Token\nManaCost:2 G\nTypes:Legendary Creature Druid\nPT:3/5\n"
                   "A:AB$ Mana | Cost$ T PayLife<2> tapXType<X/Card.token/token> | Produced$ Combo Any | Amount$ X\n"
                   "SVar:X:Count$xPaid\n"},
    // X picks but a fixed production, still counted from the picks: X green.
    {"grove", "Name:Test Grove\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T tapXType<X/Creature> | Produced$ G | Amount$ X\nSVar:X:Count$xPaid\n"},
    // X picks with no Amount$ X: the amount is not the number tapped, so it stays manual.
    {"stump", "Name:Test Stump\nTypes:Artifact\nA:AB$ Mana | Cost$ T tapXType<X/Creature> | Produced$ G\n"},
    // Amount$ X from the board, not from the picks: it is not the number tapped either.
    {"thicket", "Name:Test Thicket\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ T tapXType<X/Creature> | Produced$ Combo Any | Amount$ X\n"
                "SVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bloom", "Test Bloom Token", "Test Grove", "Test Stump", "Test Thicket"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class XTapCostTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped
    tap(Server_Player *player, const Server_Card *card, GameEventStorage &ges, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(0);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QList<int> candidatesOf(const Tapped &asked)
    {
        QList<int> ids;
        for (const int id : asked.response.sacrifice_candidates()) {
            ids.append(id);
        }
        return ids;
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return QString();
    }

    /// A tap that must be refused, tapping nothing and adding no mana.
    void expectRefused(const Server_Card *source, const QStringList &choice, const QString &reason)
    {
        const int before = totalPool(players[0]);
        const int life = players[0]->getLifeTotal();
        GameEventStorage ges;
        EXPECT_NE(tap(players[0], source, ges, choice).code, Response::RespOk);
        EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).contains(reason))
            << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
        EXPECT_EQ(totalPool(players[0]), before);
        EXPECT_EQ(players[0]->getLifeTotal(), life);
    }
};

} // namespace

TEST_F(XTapCostTest, AsksAColourThenTapsEveryPickAndMakesThatMuchMana)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    bloom->setSummoningSick(false);
    Server_Card *first = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *second = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *third = put(players[0], QStringLiteral("Test Bear"));

    GameEventStorage colour;
    const Tapped asked = tap(players[0], bloom, colour);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(asked.response.detailed_options_size(), 5) << "the colour is asked first, one mana";

    GameEventStorage picks;
    const Tapped which = tap(players[0], bloom, picks, {QStringLiteral("G")});
    ASSERT_TRUE(which.response.needs_choice());
    EXPECT_EQ(candidatesOf(which), (QList<int>{first->getId(), second->getId(), third->getId()}));
    EXPECT_FALSE(bloom->getTapped());

    GameEventStorage ges;
    const Tapped done = tap(players[0], bloom, ges,
                            {QStringLiteral("G"), QString::number(first->getId()), QString::number(second->getId()),
                             QString::number(third->getId())});
    ASSERT_EQ(done.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 3) << "one mana per permanent tapped";
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_TRUE(first->getTapped());
    EXPECT_TRUE(second->getTapped());
    EXPECT_TRUE(third->getTapped());
    EXPECT_TRUE(bloom->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "PayLife<2> is paid once";
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty()) << "tapped, not sacrificed";

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(first->getTapped());
    EXPECT_FALSE(second->getTapped());
    EXPECT_FALSE(third->getTapped());
    EXPECT_FALSE(bloom->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(XTapCostTest, EachPickChoosesItsOwnColour)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    bloom->setSummoningSick(false);
    Server_Card *first = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *second = put(players[0], QStringLiteral("Test Bear"));

    GameEventStorage ges;
    const Tapped done = tap(
        players[0], bloom, ges,
        {QStringLiteral("R"), QStringLiteral("G"), QString::number(first->getId()), QString::number(second->getId())});
    ASSERT_EQ(done.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("r")), 1);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 1);
    EXPECT_EQ(totalPool(players[0]), 2);
}

TEST_F(XTapCostTest, MorePicksThanCandidatesIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    bloom->setSummoningSick(false);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));

    expectRefused(bloom, {QStringLiteral("G"), QString::number(bear->getId()), QString::number(forest->getId())},
                  QStringLiteral("you control 1 it can tap, not 2"));
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(bloom->getTapped());
}

TEST_F(XTapCostTest, APickThatIsNotACandidateIsRefused)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    bloom->setSummoningSick(false);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    put(players[0], QStringLiteral("Test Bear"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));

    expectRefused(bloom, {QStringLiteral("G"), QString::number(bear->getId()), QString::number(forest->getId())},
                  QStringLiteral("can't be tapped for this cost"));
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(XTapCostTest, WithNothingToTapItIsRefused)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    bloom->setSummoningSick(false);
    expectRefused(bloom, {}, QStringLiteral("you control 0 it can tap, not 1"));
}

TEST_F(XTapCostTest, PicksAlsoMultiplyAFixedProduction)
{
    startGame();
    Server_Card *grove = put(players[0], QStringLiteral("Test Grove"));
    Server_Card *first = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *second = put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], grove, ges, {QString::number(first->getId()), QString::number(second->getId())}).code,
              Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 2);
    EXPECT_TRUE(first->getTapped());
    EXPECT_TRUE(second->getTapped());
}

TEST(XTapCostParse, TheRealLineIsSupportedAndAMismatchedXIsNot)
{
    const auto reasons = [](const QString &ability, const QString &extra = QString()) {
        const rules::CardScript script =
            rules::CardScript::parse(QStringLiteral("Name:R\nTypes:Artifact\nA:AB$ Mana | %1\n%2").arg(ability, extra));
        return rules::manaAbilityReasons(script.faces[0], 0);
    };
    // Hazel of the Rootbloom: tap X tokens, add X mana in any combination of colours.
    EXPECT_TRUE(reasons(QStringLiteral("Cost$ T PayLife<2> tapXType<X/Card.token/token> | Produced$ Combo Any | "
                                       "Amount$ X"),
                        QStringLiteral("SVar:X:Count$xPaid\n"))
                    .isEmpty());
    // No Amount$ X: the number tapped would not be the amount, so it stays manual with the cost's part named.
    EXPECT_EQ(reasons(QStringLiteral("Cost$ T tapXType<X/Creature> | Produced$ G")),
              QStringList{QStringLiteral("mana-cost:tapXType<X/Creature>")});
    // Amount$ X read from the board: X is not the number tapped.
    EXPECT_EQ(reasons(QStringLiteral("Cost$ T tapXType<X/Creature> | Produced$ Combo Any | Amount$ X"),
                      QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")),
              QStringList{QStringLiteral("mana-cost:tapXType<X/Creature>")});
}
