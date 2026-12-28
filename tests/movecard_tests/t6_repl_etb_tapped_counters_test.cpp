/** @file t6_repl_etb_tapped_counters_test.cpp
 *  @brief T6-REPL-ETB-TAPPED-COUNTERS: enters-tapped bodies with an Origin/ValidCause filter and the Behold unless
 *         cost. Scripts are made-up cards in Forge syntax.
 *         (RNG_Abstract *rng is provided by movecard_rng.cpp)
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    // The type a Behold cost looks for (a Jace permanent or Jace card in hand).
    {"jace", "Name:Test Jace\nManaCost:1 U\nTypes:Creature Jace\nPT:1/1\n"},
    // "As this enters, you may behold a Jace. If you don't, it enters tapped." (Theorist's Sanctum's shape.)
    {"behold", "Name:Test Behold Land\nManaCost:no cost\nTypes:Land\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | "
               "ReplacementResult$ Updated\n"
               "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ Behold<1/Jace> | UnlessPayer$ You\n"},
    // "This enters tapped if it was played from your hand." (Fetching Garden's shape.)
    {"handland", "Name:Test Hand Land\nManaCost:no cost\nTypes:Land\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Origin$ Hand | ValidCause$ LandAbility.YouCtrl | "
                 "Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ Updated\n"
                 "SVar:DBTap:DB$ Tap | Defined$ Self | ETB$ True\n"},
    // "Lands played by your opponents enter tapped." (Uphill Battle's shape, one cause.)
    {"opphold", "Name:Test Opp Hold\nManaCost:no cost\nTypes:Enchantment\n"
                "R:Event$ Moved | ValidCard$ Land | ValidCause$ LandAbility.OppCtrl | Destination$ Battlefield | "
                "ActiveZones$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ Updated\n"
                "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    // A land with no replacement of its own.
    {"plain", "Name:Test Plain Land\nManaCost:no cost\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Jace", "main");
        deck.addCard("Test Plain Land", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Behold Land", "main");
        deck.addCard("Test Hand Land", "main");
        deck.addCard("Test Opp Hold", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T6ReplEtbTappedCountersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        startGame();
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    Server_Card *fromZone(Server_Player *player, const char *from, const QString &name)
    {
        for (Server_Card *card : zone(player, from)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from the library to hand.
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        if (Server_Card *already = fromZone(player, ZoneNames::HAND, name)) {
            return already;
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() != name) {
                continue;
            }
            CardToMove cardMove;
            cardMove.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            return fromZone(player, ZoneNames::HAND, name);
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *card = toHand(player, name);
        return card ? move(player, card, ZoneNames::TABLE) : nullptr;
    }

    /// Answers the open prompt with @p options.
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    /// The index of the first prompt option whose key starts with @p prefix (the decline option is last).
    unsigned optionIndex(const QString &prefix)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no pending prompt";
            return 0;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].key.startsWith(prefix)) {
                return static_cast<unsigned>(i);
            }
        }
        ADD_FAILURE() << "no option " << prefix.toStdString();
        return 0;
    }
};

// Behold: a matching permanent already controlled is the free choice: no question, no tap.
TEST_F(T6ReplEtbTappedCountersTest, BeholdControlledTypeKeepsItUntappedWithoutAPrompt)
{
    ASSERT_NE(put(players[0], "Test Jace"), nullptr);
    Server_Card *land = put(players[0], "Test Behold Land");
    ASSERT_NE(land, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(land->getTapped());
}

// Behold: with none controlled, revealing one from hand keeps it untapped.
TEST_F(T6ReplEtbTappedCountersTest, BeholdRevealFromHandKeepsItUntapped)
{
    ASSERT_NE(toHand(players[0], "Test Jace"), nullptr);
    Server_Card *land = put(players[0], "Test Behold Land");
    ASSERT_NE(land, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(land->getTapped()) << "nothing is decided while the question waits";
    const unsigned reveal = optionIndex(QStringLiteral("reveal:"));
    ASSERT_EQ(answer(players[0], {reveal}), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// Behold: declining (or having nothing to behold) enters tapped.
TEST_F(T6ReplEtbTappedCountersTest, BeholdDeclinedEntersTapped)
{
    ASSERT_NE(toHand(players[0], "Test Jace"), nullptr);
    Server_Card *land = put(players[0], "Test Behold Land");
    ASSERT_NE(land, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    const unsigned decline = static_cast<unsigned>(pending->spec.options.size()) - 1;
    ASSERT_EQ(answer(players[0], {decline}), Response::RespOk);
    EXPECT_TRUE(land->getTapped());
}

// Behold with nothing to choose: no question, it just enters tapped.
TEST_F(T6ReplEtbTappedCountersTest, BeholdWithNothingMatchingEntersTapped)
{
    Server_Card *land = put(players[0], "Test Behold Land");
    ASSERT_NE(land, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(land->getTapped());
}

// The parser reads the cause and the matcher judges it from the move it sees.
TEST_F(T6ReplEtbTappedCountersTest, LandCauseLineIsRead)
{
    const rules::CardScriptLibrary::Lookup lookup = server.library.find(QStringLiteral("Test Hand Land"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(spec.enterTapped.causes, QStringList{"LandAbility.YouCtrl"});
    EXPECT_EQ(spec.origins, QStringList{"Hand"});
    EXPECT_EQ(rules::ReplacementSpec::matchEnterCause(spec.enterTapped.causes, QStringLiteral("Hand"), true, true),
              rules::Match::Yes);
    EXPECT_EQ(rules::ReplacementSpec::matchEnterCause(spec.enterTapped.causes, QStringLiteral("Graveyard"), true, true),
              rules::Match::No);
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(", ").toStdString();
    EXPECT_FALSE(support.etbVetoed);
}

// ValidCause LandAbility.YouCtrl + Origin Hand: a land played from hand enters tapped ...
TEST_F(T6ReplEtbTappedCountersTest, LandCauseFromHandEntersTapped)
{
    Server_Card *land = put(players[0], "Test Hand Land");
    ASSERT_NE(land, nullptr);
    EXPECT_TRUE(land->getTapped());
}

// ... and the same card put from the graveyard does not (the cause is not a land play from hand).
TEST_F(T6ReplEtbTappedCountersTest, LandCauseFromAnotherZoneDoesNotTap)
{
    Server_Card *card = toHand(players[0], "Test Hand Land");
    ASSERT_NE(card, nullptr);
    card = move(players[0], card, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    card = move(players[0], card, ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->getTapped());
}

// A global line with ValidCause LandAbility.OppCtrl taps only the opponents' land plays.
TEST_F(T6ReplEtbTappedCountersTest, GlobalLineJudgesTheCauseController)
{
    ASSERT_NE(put(players[0], "Test Opp Hold"), nullptr);
    Server_Card *own = put(players[0], "Test Plain Land");
    ASSERT_NE(own, nullptr);
    EXPECT_FALSE(own->getTapped());

    Server_Card *theirs = put(players[1], "Test Plain Land");
    ASSERT_NE(theirs, nullptr);
    EXPECT_TRUE(theirs->getTapped());
}
} // namespace
