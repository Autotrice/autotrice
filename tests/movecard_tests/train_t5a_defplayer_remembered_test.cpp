/** @file train_t5a_defplayer_remembered_test.cpp
 *  @brief T5A-DEFPLAYER-REMEMBERED: RememberedController/Owner, Player.IsRemembered, Opponent.IsRemembered and the
 *         negated NonRemembered forms resolve players from the resolve's remembered set, and the
 *         -without-producer chain checks require a producer before they are automated. Made-up Forge scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    // Each player discards their hand, remembering who discarded; opponents who did not lose 3 life.
    {"memory_opponent",
     "Name:Test Memory Opponent\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Discard | Defined$ Player | Mode$ Hand | RememberDiscardingPlayers$ True | SubAbility$ DBLose\n"
     "SVar:DBLose:DB$ LoseLife | Defined$ Opponent.!IsRemembered | LifeAmount$ 3\n"},
    // Each player discards their hand, remembering the cards; every player who did not loses 2 life.
    {"memory_complement",
     "Name:Test Memory Complement\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Discard | Defined$ Player | Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBLose\n"
     "SVar:DBLose:DB$ LoseLife | Defined$ NonRememberedController | LifeAmount$ 2\n"},
    // Each opponent discards their hand; the opponents who did not lose 2 life.
    {"memory_opp_complement",
     "Name:Test Memory Opp Non Complement\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Discard | Defined$ Opponent | Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBLose\n"
     "SVar:DBLose:DB$ LoseLife | Defined$ OppNonRememberedController | LifeAmount$ 2\n"},
    // Each player discards their hand; the players who did gain 1 life.
    {"memory_players",
     "Name:Test Memory Remembered Players\nManaCost:1 W\nTypes:Sorcery\n"
     "A:SP$ Discard | Defined$ Player | Mode$ Hand | RememberDiscardingPlayers$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"},
    // Each opponent discards their hand; the discarded cards' controller gains 2 life.
    {"memory_controller",
     "Name:Test Memory Controller\nManaCost:1 W\nTypes:Sorcery\n"
     "A:SP$ Discard | Defined$ Opponent | Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ RememberedController | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Memory Opponent", "Test Memory Complement", "Test Memory Opp Non Complement",
          "Test Memory Remembered Players", "Test Memory Controller"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const rules::AbilitySupport &ability : s.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

/// One spell line (and its SVar chain), as a made-up card.
QStringList spell(const char *ability, const char *extra = "")
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n%2")
                         .arg(QString::fromLatin1(ability), QString::fromLatin1(extra)));
}

class T5DefplayerRememberedTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone)
    {
        return int(player->getZones().value(zone)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getLifeTotal();
    }

    static void resolve(Server_Player *player, Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }
};

} // namespace

TEST(T5DefplayerRememberedSpec, PlayerForms)
{
    using Kind = rules::PlayerSpec::Kind;
    const rules::PlayerSpec each = rules::PlayerSpec::parse(QStringLiteral("Player.IsRemembered"));
    EXPECT_EQ(each.kind, Kind::IsRemembered);
    EXPECT_EQ(each.base, Kind::Each);
    EXPECT_FALSE(each.negated);

    const rules::PlayerSpec opponents = rules::PlayerSpec::parse(QStringLiteral("Opponent.IsRemembered"));
    EXPECT_EQ(opponents.kind, Kind::IsRemembered);
    EXPECT_EQ(opponents.base, Kind::Opponents);
    EXPECT_FALSE(opponents.negated);

    const rules::PlayerSpec negated = rules::PlayerSpec::parse(QStringLiteral("Opponent.!IsRemembered"));
    EXPECT_EQ(negated.kind, Kind::IsRemembered);
    EXPECT_EQ(negated.base, Kind::Opponents);
    EXPECT_TRUE(negated.negated);

    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("Player.Opponent.!IsRemembered")).base, Kind::Opponents);
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("You.IsRemembered")).base, Kind::You);
}

TEST(T5DefplayerRememberedSpec, RememberedControllerAndOwnerForms)
{
    using Kind = rules::PlayerSpec::Kind;
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("RememberedController")).kind, Kind::RememberedController);
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("RememberedOwner")).kind, Kind::RememberedOwner);
    // A delayed trigger's carried cards are this resolve's remembered set.
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("DelayTriggerRememberedController")).kind,
              Kind::RememberedController);

    const rules::PlayerSpec non = rules::PlayerSpec::parse(QStringLiteral("NonRememberedController"));
    EXPECT_EQ(non.kind, Kind::RememberedController);
    EXPECT_TRUE(non.negated);
    EXPECT_FALSE(non.opponentsOnly);

    const rules::PlayerSpec opp = rules::PlayerSpec::parse(QStringLiteral("OppNonRememberedController"));
    EXPECT_EQ(opp.kind, Kind::RememberedController);
    EXPECT_TRUE(opp.negated);
    EXPECT_TRUE(opp.opponentsOnly);

    EXPECT_TRUE(rules::PlayerSpec::parse(QStringLiteral("NonRememberedOwner")).negated);
}

TEST(T5DefplayerRememberedSpec, RememberedPlayerFormsNeedAProducer)
{
    // A Discard that remembers the players who discarded feeds a later Opponent.!IsRemembered.
    EXPECT_TRUE(spell("Discard | Defined$ Player | Mode$ Hand | RememberDiscardingPlayers$ True | "
                      "SubAbility$ DBLose",
                      "SVar:DBLose:DB$ LoseLife | Defined$ Opponent.!IsRemembered | LifeAmount$ 3")
                    .isEmpty());
    // Without one, nobody is named and the resolve would refuse.
    EXPECT_TRUE(spell("LoseLife | Defined$ Opponent.!IsRemembered | LifeAmount$ 3")
                    .contains(QStringLiteral("defined:LoseLife.Opponent.!IsRemembered-without-producer")));

    EXPECT_TRUE(spell("Discard | Defined$ Player | Mode$ Hand | RememberDiscardingPlayers$ True | "
                      "SubAbility$ DBGain",
                      "SVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1")
                    .isEmpty());
    EXPECT_TRUE(spell("GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1")
                    .contains(QStringLiteral("defined:GainLife.Player.IsRemembered-without-producer")));
}

TEST(T5DefplayerRememberedSpec, RememberedControllerFormsNeedARememberingLink)
{
    EXPECT_TRUE(spell("Discard | Defined$ Opponent | Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBGain",
                      "SVar:DBGain:DB$ GainLife | Defined$ RememberedController | LifeAmount$ 2")
                    .isEmpty());
    EXPECT_TRUE(spell("GainLife | Defined$ RememberedController | LifeAmount$ 2")
                    .contains(QStringLiteral("defined:GainLife.RememberedController-without-producer")));
    EXPECT_TRUE(spell("GainLife | Defined$ RememberedOwner | LifeAmount$ 2")
                    .contains(QStringLiteral("defined:GainLife.RememberedOwner-without-producer")));
}

TEST(T5DefplayerRememberedSpec, NonRememberedControllerNeedsARememberingLink)
{
    EXPECT_TRUE(spell("Discard | Defined$ Player | Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBLose",
                      "SVar:DBLose:DB$ LoseLife | Defined$ NonRememberedController | LifeAmount$ 2")
                    .isEmpty());
    EXPECT_TRUE(spell("LoseLife | Defined$ OppNonRememberedController | LifeAmount$ 2")
                    .contains(QStringLiteral("defined:LoseLife.OppNonRememberedController-without-producer")));
}

TEST_F(T5DefplayerRememberedTest, OpponentNotRememberedLosesLife)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND); // P1 discards, so is remembered
    Server_Card *spellCard = put(players[0], QStringLiteral("Test Memory Opponent"), ZoneNames::STACK);

    resolve(players[0], spellCard);

    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40) << "the remembered opponent is not named";
    EXPECT_EQ(life(players[2]), 37) << "the opponent who did not discard loses 3";
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 0);
}

TEST_F(T5DefplayerRememberedTest, NonRememberedControllerIsTheComplement)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND); // only P1 discards
    Server_Card *spellCard = put(players[0], QStringLiteral("Test Memory Complement"), ZoneNames::STACK);

    resolve(players[0], spellCard);

    EXPECT_EQ(life(players[0]), 38) << "the caster did not discard either";
    EXPECT_EQ(life(players[1]), 40) << "the remembered controller is left out";
    EXPECT_EQ(life(players[2]), 38);
}

TEST_F(T5DefplayerRememberedTest, OppNonRememberedControllerKeepsToOpponents)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spellCard = put(players[0], QStringLiteral("Test Memory Opp Non Complement"), ZoneNames::STACK);

    resolve(players[0], spellCard);

    EXPECT_EQ(life(players[0]), 40) << "the caster is not an opponent";
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 38);
}

TEST_F(T5DefplayerRememberedTest, RememberedPlayersGainLife)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spellCard = put(players[0], QStringLiteral("Test Memory Remembered Players"), ZoneNames::STACK);

    resolve(players[0], spellCard);

    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 41) << "only the player who discarded is remembered";
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(T5DefplayerRememberedTest, RememberedControllerGainsLife)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND); // P2 discards nothing
    Server_Card *spellCard = put(players[0], QStringLiteral("Test Memory Controller"), ZoneNames::STACK);

    resolve(players[0], spellCard);

    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 42) << "the remembered card's controller gains 2";
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(T5DefplayerRememberedTest, ResolveIsUndoneAsOneUnit)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spellCard = put(players[0], QStringLiteral("Test Memory Controller"), ZoneNames::STACK);
    resolve(players[0], spellCard);
    EXPECT_EQ(life(players[1]), 42);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 0);

    Command_UndoResolve cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);

    EXPECT_EQ(life(players[1]), 40) << "the life gain is taken back";
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 1) << "the discarded card is back in its owner's hand";
}
