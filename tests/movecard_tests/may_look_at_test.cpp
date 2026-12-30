/** @file may_look_at_test.cpp
 *  @brief MAYLOOKAT-TOPLIB: `MayLookAt$` statics on the top card of a library (Oracle of Mul Daya, Traveling Chocobo,
 *         Realmwalker). Real Forge scripts when FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_top_card_statics.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

/// Counts the top cards each player was shown, and the zone-property events.
class WatchingUserInterface : public Server_AbstractUserInterface
{
public:
    WatchingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_RevealCards::ext)) {
                const auto &reveal = event.GetExtension(Event_RevealCards::ext);
                if (reveal.zone_name() == ZoneNames::DECK && reveal.cards_size() > 0) {
                    shownTopCards.append(QString::fromStdString(reveal.cards(0).name()));
                }
            }
            if (event.HasExtension(Event_ChangeZoneProperties::ext)) {
                zoneEvents.append(event.GetExtension(Event_ChangeZoneProperties::ext));
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QStringList shownTopCards;
    QList<Event_ChangeZoneProperties> zoneEvents;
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

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

QString readScript(const char *rel)
{
    QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

/// The MayLookAt line of a real script.
rules::LookTopStatic lookLineOf(const char *rel)
{
    for (const QString &line : readScript(rel).split(QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1String("S:")) && line.contains(QLatin1String("MayLookAt$"))) {
            return rules::LookTopStatic::parse(rules::ScriptAbility::parse(line.mid(2).trimmed()));
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Oracle of Mul Daya", "Traveling Chocobo", "Realmwalker", "Bane Alley Broker",
                             "Test Command Seer", "Test Gated Seer", "Test Opponent Seer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MayLookAtTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    WatchingUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const char *rel : {"o/oracle_of_mul_daya.txt", "t/traveling_chocobo.txt", "r/realmwalker.txt",
                                "b/bane_alley_broker.txt", "f/forest.txt"}) {
            const QString text = readScript(rel);
            ASSERT_FALSE(text.isEmpty()) << rel;
            server.library.addScript(QString::fromLatin1(rel), text);
        }
        // Made-up hosts for the shapes no real card in the deck has: a command-zone host, and a host whose
        // IsPresent$ condition holds or fails.
        server.library.addScript("command_seer",
                                 "Name:Test Command Seer\nManaCost:1\nTypes:Creature Human Wizard\nPT:1/1\n"
                                 "S:Mode$ Continuous | EffectZone$ Command | Affected$ Card.TopLibrary | "
                                 "AffectedZone$ Library | MayLookAt$ Player | Description$ Players play with the top "
                                 "card of their libraries revealed.\n");
        server.library.addScript(
            "gated_seer", "Name:Test Gated Seer\nManaCost:1\nTypes:Creature Human Wizard\nPT:1/1\n"
                          "S:Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | "
                          "MayLookAt$ Player | IsPresent$ Creature.YouCtrl | Secondary$ True | Description$ Play "
                          "with the top card of your library revealed.\n");
        server.library.addScript("opponent_seer",
                                 "Name:Test Opponent Seer\nManaCost:1\nTypes:Creature Human Wizard\nPT:1/1\n"
                                 "S:Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | "
                                 "MayLookAt$ Player | IsPresent$ Creature.OppCtrl | Secondary$ True | Description$ "
                                 "Play with the top card of your library revealed.\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new WatchingUserInterface(&server, users[i]);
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

    void startGame(bool automate = true, bool commander = false)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A manual Command_MoveCard of @p card (by id, or by position in the library), as a client sends it.
    Response::ResponseCode move(Server_Player *player, const char *fromZone, int cardId, const char *toZone)
    {
        GameCommand command;
        auto *m = command.MutableExtension(Command_MoveCard::ext);
        m->set_start_player_id(player->getPlayerId());
        m->set_start_zone(fromZone);
        m->set_target_player_id(player->getPlayerId());
        m->set_target_zone(toZone);
        m->set_x(0);
        m->set_y(0);
        m->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        return run(player, command);
    }

    /// Puts the card called @p name onto its owner's battlefield through the command path; returns it.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const bool deck = QString(from) == ZoneNames::DECK;
                    EXPECT_EQ(move(player, from, deck ? i : cards[i]->getId(), ZoneNames::TABLE), Response::RespOk);
                    for (Server_Card *c : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (c->getName() == name) {
                            return c;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode setManual(Server_Player *player, bool reveal)
    {
        GameCommand command;
        auto *c = command.MutableExtension(Command_ChangeZoneProperties::ext);
        c->set_zone_name(ZoneNames::DECK);
        c->set_always_reveal_top_card(reveal);
        return run(player, command);
    }

    ServerInfo_Zone deckInfoFor(Server_Player *owner, Server_Player *recipient)
    {
        ServerInfo_Zone info;
        zone(owner, ZoneNames::DECK)->getInfo(&info, recipient, false);
        return info;
    }
};

TEST(LookTopParser, ReadsTheRealCardsAndRefusesTheRest)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const auto oracle = lookLineOf("o/oracle_of_mul_daya.txt");
    EXPECT_TRUE(oracle.isSupported()) << oracle.reasons.join(',').toStdString();
    EXPECT_EQ(oracle.show, rules::LookTopStatic::Show::Reveal);
    EXPECT_FALSE(oracle.allLibraries);
    for (const char *rel : {"t/traveling_chocobo.txt", "r/realmwalker.txt"}) {
        const auto look = lookLineOf(rel);
        EXPECT_TRUE(look.isSupported()) << rel << ": " << look.reasons.join(',').toStdString();
        EXPECT_EQ(look.show, rules::LookTopStatic::Show::Look) << rel;
    }

    auto reasonsOf = [](const char *line) {
        return rules::LookTopStatic::parse(rules::ScriptAbility::parse(QString::fromUtf8(line))).reasons;
    };
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.TopLibrary | AffectedZone$ Library | MayLookAt$ Player")
                    .isEmpty());
    EXPECT_TRUE(
        reasonsOf("Mode$ Continuous | Affected$ Card.YouOwn+TopLibrary | AffectedZone$ Library | MayLookAt$ You")
            .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.TopLibrary | AffectedZone$ Library | MayLookAt$ You")
                    .contains(QStringLiteral("maylookat:look-other-library")));
    EXPECT_FALSE(reasonsOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | IsPresent$ Card.Self+IsSolved | "
                           "AffectedZone$ Library | MayLookAt$ You")
                     .contains(QStringLiteral("maylookat:selector:IsSolved")));
    // A private look at hidden exiled cards is read (with or without something to play); a shared one (which would
    // have to turn them face up for everyone), a look at a hand are not.
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | MayLookAt$ You | "
                          "MayPlay$ True")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.ExiledWithSource | AffectedZone$ Exile | "
                          "MayLookAt$ You")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | MayLookAt$ Player | "
                          "MayPlay$ True")
                    .contains(QStringLiteral("maylookat:exile-shared")));
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.RememberedPlayerOwn | AffectedZone$ Hand | MayLookAt$ You")
                    .contains(QStringLiteral("maylookat:zone.Hand")));
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.TopLibrary+RememberedPlayerCtrl | AffectedZone$ Library | "
                          "MayLookAt$ You")
                    .contains(QStringLiteral("maylookat:selector.RememberedPlayerCtrl")));
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Creature.TopLibrary+YouCtrl | AffectedZone$ Library | "
                          "MayLookAt$ You")
                    .contains(QStringLiteral("maylookat:selector")));
    // `All` is a host that may sit anywhere, a command-zone host is the vanguard / plane case: both are read.
    EXPECT_TRUE(
        reasonsOf("Mode$ Continuous | Affected$ Card.Self+TopLibrary | AffectedZone$ Library | EffectZone$ All | "
                  "MayLookAt$ You")
            .isEmpty());
    EXPECT_TRUE(
        reasonsOf("Mode$ Continuous | Affected$ Card.TopLibrary | AffectedZone$ Library | EffectZone$ Command | "
                  "MayLookAt$ Player")
            .isEmpty());

    // A combined line: the look part no longer keeps the play part manual.
    const auto both = rules::PlayPermissionStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | "
                                                   "AffectedZone$ Library | MayLookAt$ Player | MayPlay$ True")));
    EXPECT_TRUE(both.isSupported()) << both.reasons.join(',').toStdString();
    const auto typed = rules::PlayPermissionStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature.TopLibrary+YouCtrl | "
                                                   "AffectedZone$ Library | MayLookAt$ You | MayPlay$ True")));
    EXPECT_TRUE(typed.isSupported()) << typed.reasons.join(',').toStdString();
    EXPECT_TRUE(typed.mayLookPrivate);
    const auto privately = rules::PlayPermissionStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | "
                                                   "AffectedZone$ Library | MayLookAt$ You | MayPlay$ True")));
    EXPECT_TRUE(privately.isSupported()) << privately.reasons.join(',').toStdString();
    EXPECT_TRUE(privately.mayLookPrivate);
    // A private look over every library cannot be shown for an opponent's top card, so the play part stays manual.
    const auto everyLibrary = rules::PlayPermissionStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.TopLibrary | "
                                                   "AffectedZone$ Library | MayLookAt$ You | MayPlay$ True")));
    EXPECT_TRUE(everyLibrary.reasons.contains(QStringLiteral("mayplay:look-at")));
    // A private look at exiled cards makes them playable too.
    const auto exiled = rules::PlayPermissionStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.IsRemembered | "
                                                   "AffectedZone$ Exile | MayLookAt$ You | MayPlay$ True")));
    EXPECT_TRUE(exiled.isSupported()) << exiled.reasons.join(',').toStdString();
    EXPECT_TRUE(exiled.mayLookPrivate);
}

TEST(LookTopParser, CoverageNoLongerBlocksTheThreeFaces)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *rel : {"o/oracle_of_mul_daya.txt", "t/traveling_chocobo.txt", "r/realmwalker.txt"}) {
        rules::CardScriptLibrary library;
        library.addScript(QString::fromLatin1(rel), readScript(rel));
        const auto script = library.load(QString::fromLatin1(rel));
        ASSERT_TRUE(script) << rel;
        for (const rules::CardFace &face : script->faces) {
            const rules::FaceSupport support = rules::checkSupport(face);
            for (const QString &reason : support.vetoReasons) {
                EXPECT_FALSE(reason.contains(QLatin1String("MayLookAt")) ||
                             reason.contains(QLatin1String("TopLibrary")) ||
                             reason.contains(QLatin1String("AffectedZone.Library")))
                    << rel << ": " << reason.toStdString();
            }
        }
    }
}

TEST_F(MayLookAtTest, OracleRevealsTheTopCardToEveryoneAndLetsItsLandBePlayed)
{
    startGame();
    Server_Player *me = players[0];
    Server_CardZone *deck = zone(me, ZoneNames::DECK);
    EXPECT_FALSE(deck->getAlwaysRevealTopCard());
    uis[1]->shownTopCards.clear();

    ASSERT_NE(cast(me, QStringLiteral("Oracle of Mul Daya")), nullptr);
    EXPECT_TRUE(deck->getAlwaysRevealTopCard());
    EXPECT_FALSE(zone(players[1], ZoneNames::DECK)->getAlwaysRevealTopCard()); // only its controller's library
    ASSERT_FALSE(uis[1]->zoneEvents.isEmpty());
    EXPECT_TRUE(uis[1]->zoneEvents.last().always_reveal_top_card());
    EXPECT_FALSE(uis[1]->shownTopCards.isEmpty());                     // the opponent sees it too
    EXPECT_TRUE(deckInfoFor(me, players[1]).always_reveal_top_card()); // and a reconnecting player is told

    // "You may play lands from the top of your library": the revealed top Forest is listed.
    const Server_Card *top = deck->getCards().first();
    if (top->getName() == QLatin1String("Forest")) {
        bool listed = false;
        for (const auto &p : serverrules::playPermissionsOf(game, server.library, me->getPlayerId())) {
            listed = listed || (p.zone == ZoneNames::DECK && p.cardId == top->getId());
        }
        EXPECT_TRUE(listed);
    }
}

TEST_F(MayLookAtTest, ChocoboShowsTheTopCardOnlyToItsController)
{
    startGame();
    Server_Player *me = players[0];
    Server_CardZone *deck = zone(me, ZoneNames::DECK);
    uis[0]->shownTopCards.clear();
    uis[1]->shownTopCards.clear();

    ASSERT_NE(cast(me, QStringLiteral("Traveling Chocobo")), nullptr);
    EXPECT_TRUE(deck->getAlwaysLookAtTopCard());
    EXPECT_FALSE(deck->getAlwaysRevealTopCard());
    EXPECT_FALSE(uis[0]->shownTopCards.isEmpty());
    EXPECT_TRUE(uis[1]->shownTopCards.isEmpty());
}

TEST_F(MayLookAtTest, TheFlagGoesWhenTheHostLeavesAndTheManualSettingIsKept)
{
    startGame();
    Server_Player *me = players[0];
    Server_CardZone *deck = zone(me, ZoneNames::DECK);
    Server_Card *oracle = cast(me, QStringLiteral("Oracle of Mul Daya"));
    ASSERT_NE(oracle, nullptr);
    ASSERT_TRUE(deck->getAlwaysRevealTopCard());

    ASSERT_EQ(move(me, ZoneNames::TABLE, oracle->getId(), ZoneNames::GRAVE), Response::RespOk);
    EXPECT_FALSE(deck->getAlwaysRevealTopCard());
    ASSERT_FALSE(uis[0]->zoneEvents.isEmpty());
    EXPECT_FALSE(uis[0]->zoneEvents.last().always_reveal_top_card());

    // The player's own setting survives a static coming and going.
    ASSERT_EQ(setManual(me, true), Response::RespOk);
    Server_Card *realmwalker = cast(me, QStringLiteral("Realmwalker"));
    ASSERT_NE(realmwalker, nullptr);
    ASSERT_EQ(move(me, ZoneNames::TABLE, realmwalker->getId(), ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(deck->getAlwaysRevealTopCard());
}

TEST_F(MayLookAtTest, TurningTheSettingOffWhileAStaticHoldsItIsAnsweredWithTheEffectiveValue)
{
    startGame();
    Server_Player *me = players[0];
    ASSERT_EQ(setManual(me, true), Response::RespOk);
    ASSERT_NE(cast(me, QStringLiteral("Oracle of Mul Daya")), nullptr);
    uis[1]->zoneEvents.clear();
    ASSERT_EQ(setManual(me, false), Response::RespOk);
    EXPECT_TRUE(zone(me, ZoneNames::DECK)->getAlwaysRevealTopCard());
    ASSERT_FALSE(uis[1]->zoneEvents.isEmpty());
    EXPECT_TRUE(uis[1]->zoneEvents.last().always_reveal_top_card());
}

TEST_F(MayLookAtTest, TurningTheSettingOnWhileAStaticHoldsItIsAcceptedAndStored)
{
    startGame();
    Server_Player *me = players[0];
    Server_CardZone *deck = zone(me, ZoneNames::DECK);

    // Look-at: Traveling Chocobo forces it on; the player's own request is still accepted and stored.
    Server_Card *chocobo = cast(me, QStringLiteral("Traveling Chocobo"));
    ASSERT_NE(chocobo, nullptr);
    ASSERT_TRUE(deck->getAlwaysLookAtTopCard());
    ASSERT_FALSE(deck->getOwnAlwaysLookAtTopCard());
    GameCommand lookCommand;
    auto *look = lookCommand.MutableExtension(Command_ChangeZoneProperties::ext);
    look->set_zone_name(ZoneNames::DECK);
    look->set_always_look_at_top_card(true);
    ASSERT_EQ(run(me, lookCommand), Response::RespOk);
    EXPECT_TRUE(deck->getOwnAlwaysLookAtTopCard());
    ASSERT_EQ(move(me, ZoneNames::TABLE, chocobo->getId(), ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(deck->getAlwaysLookAtTopCard());

    // Reveal: the same through Oracle of Mul Daya.
    Server_Card *oracle = cast(me, QStringLiteral("Oracle of Mul Daya"));
    ASSERT_NE(oracle, nullptr);
    ASSERT_TRUE(deck->getAlwaysRevealTopCard());
    ASSERT_FALSE(deck->getOwnAlwaysRevealTopCard());
    ASSERT_EQ(setManual(me, true), Response::RespOk);
    EXPECT_TRUE(deck->getOwnAlwaysRevealTopCard());
    ASSERT_EQ(move(me, ZoneNames::TABLE, oracle->getId(), ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(deck->getAlwaysRevealTopCard());
}

TEST_F(MayLookAtTest, ACommandZoneHostRevealsEveryTopCard)
{
    startGame(true, /*commander=*/true); // the command zone exists only in a Commander game
    Server_Player *me = players[0];
    Server_CardZone *myDeck = zone(me, ZoneNames::DECK);
    Server_CardZone *theirDeck = zone(players[1], ZoneNames::DECK);
    EXPECT_FALSE(myDeck->getAlwaysRevealTopCard());

    // Put the command-zone host there from wherever it is (hand or library), as a commander would be.
    Server_Card *seer = nullptr;
    Server_CardZone *from = nullptr;
    for (const char *name : {ZoneNames::HAND, ZoneNames::DECK}) {
        for (Server_Card *card : zone(me, name)->getCards()) {
            if (!seer && card->getName() == QLatin1String("Test Command Seer")) {
                seer = card;
                from = zone(me, name);
            }
        }
    }
    ASSERT_NE(seer, nullptr);
    Server_CardZone *command = zone(me, ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    // A command runs this pass at its end; here the zones are changed directly to keep the host in the command zone.
    from->removeCard(seer);
    command->insertCard(seer, -1, 0);
    GameEventStorage ges;
    serverrules::applyTopCardStatics(game, ges);
    EXPECT_TRUE(myDeck->getAlwaysRevealTopCard());
    EXPECT_TRUE(theirDeck->getAlwaysRevealTopCard()); // no owner word: every library

    command->removeCard(seer);
    zone(me, ZoneNames::GRAVE)->insertCard(seer, -1, 0);
    GameEventStorage back;
    serverrules::applyTopCardStatics(game, back);
    EXPECT_FALSE(myDeck->getAlwaysRevealTopCard());
    EXPECT_FALSE(theirDeck->getAlwaysRevealTopCard());
}

TEST_F(MayLookAtTest, AHostConditionGatesTheTopCardReveal)
{
    startGame();
    Server_Player *me = players[0];
    Server_CardZone *deck = zone(me, ZoneNames::DECK);
    // No opponent creature: `IsPresent$ Creature.OppCtrl` does not hold, so the look does not apply.
    ASSERT_NE(cast(me, QStringLiteral("Test Opponent Seer")), nullptr);
    EXPECT_FALSE(deck->getAlwaysRevealTopCard());
    // The host itself is a creature you control: this condition holds.
    ASSERT_NE(cast(me, QStringLiteral("Test Gated Seer")), nullptr);
    EXPECT_TRUE(deck->getAlwaysRevealTopCard());
}

TEST_F(MayLookAtTest, AnExileLookShowsOnlyTheCardsExiledWithItsHost)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    Server_Card *broker = cast(me, QStringLiteral("Bane Alley Broker"));
    ASSERT_NE(broker, nullptr);
    // Two hidden exiled cards: one the broker exiled, one an opponent's (a foretold or hideaway card).
    const auto moveToExile = [this](Server_Player *player) -> Server_Card * {
        for (const char *name : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *z = zone(player, name);
            if (!z || z->getCards().isEmpty()) {
                continue;
            }
            Server_Card *card = z->getCards().first();
            z->removeCard(card);
            zone(player, ZoneNames::EXILE)->insertCard(card, -1, 0);
            card->setFaceDown(true);
            return card;
        }
        return nullptr;
    };
    Server_Card *mine = moveToExile(me);
    Server_Card *theirs = moveToExile(them);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    // The exiled-with record the broker's ability leaves.
    EffectStatic record;
    record.controllerId = me->getPlayerId();
    record.sourcePlayerId = me->getPlayerId();
    record.sourceCard = broker;
    record.sourceCardId = broker->getId();
    record.sourceZoneChanges = broker->getZoneChanges();
    record.exiledWith = true;
    record.remembered.append(recordObject(mine));
    game->addEffectStatic(record);

    GameEventStorage ges;
    serverrules::applyTopCardStatics(game, ges);
    EXPECT_TRUE(mine->mayLookFaceDown(me->getPlayerId()));
    EXPECT_FALSE(theirs->mayLookFaceDown(me->getPlayerId())); // not exiled with the broker
}

TEST_F(MayLookAtTest, AutomationOffShowsNothing)
{
    startGame(false);
    Server_Player *me = players[0];
    ASSERT_NE(cast(me, QStringLiteral("Oracle of Mul Daya")), nullptr);
    ASSERT_NE(cast(me, QStringLiteral("Traveling Chocobo")), nullptr);
    EXPECT_FALSE(zone(me, ZoneNames::DECK)->getAlwaysRevealTopCard());
    EXPECT_FALSE(zone(me, ZoneNames::DECK)->getAlwaysLookAtTopCard());
}

} // namespace
