/** @file train_t8_363_acting_player_reader_repeatplayers_p1_test.cpp
 *  @brief RepeatEach RepeatPlayers$ read through PlayerSpec: Player.Allies, OppNonTriggeredDefender,
 *         Opponent.LostLifeThisTurn and Player.HasCardsInHand_Card_LTX. Scripts are the Forge
 *         lines of the cards named in each test.
 *  @ingroup Tests
 */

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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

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
    {"tales", "Name:Test Tales\nManaCost:3 U\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Player.HasCardsInHand_Card_LTX | RepeatSubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"
              "SVar:X:PlayerCountPlayers$HighestCardsInHand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Tales", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatPlayersReaderTest : public ::testing::Test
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Resolves @p name cast by the middle seat and returns the players in the order their life changed.
    QList<int> lifeOrder(const QString &name)
    {
        Server_Card *spell = put(players[1], name, ZoneNames::STACK);
        if (!spell) {
            return {};
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[1]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        QList<int> order;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_SetCounter::ext)) {
                order.append(event.player_id());
            }
        }
        return order;
    }

    QList<int> ids(std::initializer_list<int> seats) const
    {
        QList<int> out;
        for (int seat : seats) {
            out.append(players[seat]->getPlayerId());
        }
        return out;
    }
};

} // namespace

TEST_F(RepeatPlayersReaderTest, PlayersWithFewerCardsThanTheMostRunThePass)
{
    startGame();
    // Hands start empty: the outer seats draw one card, the caster holds none, so only the caster holds fewer.
    put(players[0], "Forest", ZoneNames::HAND);
    put(players[2], "Forest", ZoneNames::HAND);
    EXPECT_EQ(lifeOrder("Test Tales"), ids({1}));
}

TEST_F(RepeatPlayersReaderTest, EveryPlayerBelowTheMostRunsAPass)
{
    startGame();
    put(players[2], "Forest", ZoneNames::HAND);
    EXPECT_EQ(lifeOrder("Test Tales"), ids({0, 1}));
}

TEST(RepeatPlayersReaderSupportTest, TheFiveFormsLeaveTheCoverageDump)
{
    // Imperial Mask
    EXPECT_TRUE(faceReasons("A:SP$ RepeatEach | RepeatPlayers$ Player.Allies | RepeatSubAbility$ DBClone\n"
                            "SVar:DBClone:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n")
                    .isEmpty());
    // Shredder, Shadow Master (an Attacks trigger names the defender)
    EXPECT_TRUE(faceReasons("T:Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player | Execute$ TrigCopy\n"
                            "SVar:TrigCopy:DB$ RepeatEach | RepeatPlayers$ OppNonTriggeredDefender | "
                            "RepeatSubAbility$ DBGain\n"
                            "SVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n")
                    .isEmpty());
    // Papalymo Totolymo
    EXPECT_TRUE(faceReasons("A:AB$ RepeatEach | Cost$ T | RepeatPlayers$ Opponent.LostLifeThisTurn | "
                            "RepeatSubAbility$ DBLose\n"
                            "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n")
                    .isEmpty());
    // Tales of the Ancestors
    EXPECT_TRUE(faceReasons("A:SP$ RepeatEach | RepeatPlayers$ Player.HasCardsInHand_Card_LTX | "
                            "RepeatSubAbility$ DBLose\n"
                            "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"
                            "SVar:X:PlayerCountPlayers$HighestCardsInHand\n")
                    .isEmpty());
}

TEST(RepeatPlayersReaderSupportTest, ANotedForFilterIsReadFromTheNotesOfTheSameChain)
{
    // Imposing Grandeur / Seize the Spotlight: the players are noted by earlier links of the same chain; the loop
    // stays a marker until the resolver has planned those, so the support check no longer refuses the form.
    for (const char *name : {"Player.NotedForDiscard", "Player.NotedForFame"}) {
        const QStringList reasons =
            faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ %1 | "
                                       "RepeatSubAbility$ DBLose\n"
                                       "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | "
                                       "LifeAmount$ 1\n")
                            .arg(QLatin1String(name)));
        EXPECT_FALSE(reasons.contains(QStringLiteral("param:RepeatEach.RepeatPlayers:%1").arg(QLatin1String(name))))
            << name;
    }
}

TEST(RepeatPlayersReaderSupportTest, ALessThanFilterWithAnyOtherXStaysManual)
{
    const QStringList reasons = faceReasons("A:SP$ RepeatEach | RepeatPlayers$ Player.HasCardsInHand_Card_LTX | "
                                            "RepeatSubAbility$ DBLose\n"
                                            "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | "
                                            "LifeAmount$ 1\nSVar:X:Count$YourLifeTotal\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:RepeatEach.RepeatPlayers:Player.HasCardsInHand_Card_LTX")));
}

TEST(RepeatPlayersReaderSupportTest, YourTeamIsTheCasterAloneAndLeavesTheCoverageDump)
{
    // Azra Bladeseeker: no teams in the engine, so the caster's team is the caster.
    const QStringList reasons = faceReasons(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
        "TrigExploration\n"
        "SVar:TrigExploration:DB$ RepeatEach | RepeatPlayers$ Player.YourTeam | RepeatSubAbility$ DBDiscardToDraw\n"
        "SVar:DBDiscardToDraw:DB$ Draw | Defined$ Player.IsRemembered | UnlessCost$ Discard<1/Card> | "
        "UnlessPayer$ Player.IsRemembered | UnlessSwitched$ True\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:RepeatEach.RepeatPlayers:Player.YourTeam")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
}
