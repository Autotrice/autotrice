/** @file t8_1036_monk_class_exile_mayplay_test.cpp
 *  @brief t8-1036: an Animate that grants a CheckSVar-gated `MayPlay$` static to a card kept in exile (Monk Class).
 *         The permission is listed only while the gate holds, ends when the card leaves exile, and a gated grant on a
 *         battlefield permanent (or with an unreadable gate) stays refused. Runtime uses made-up scripts; the support
 *         verdict reads the real Forge script.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"grove", "Name:Test Grove\nTypes:Land\n"},
    {"spell", "Name:Test Spell\nManaCost:1\nTypes:Instant\n"},
    {"upkeeper", "Name:Test Upkeeper\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile\n"
                 "SVar:TrigExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                 "RememberChanged$ True | SubAbility$ DBMayPlay\n"
                 "SVar:DBMayPlay:DB$ Animate | Defined$ Remembered | staticAbilities$ StPlay | Duration$ Permanent | "
                 "SubAbility$ DBCleanup\n"
                 "SVar:StPlay:Mode$ Continuous | MayPlay$ True | EffectZone$ Exile | Affected$ Card.Self+nonLand | "
                 "AffectedZone$ Exile | CheckSVar$ YouCastThisTurn | Description$ x\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                 "SVar:YouCastThisTurn:Count$ThisTurnCast_Card.YouCtrl\n"},
    {"exiler", "Name:Test Exiler\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Dig | Cost$ 0 | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
               "RememberChanged$ True | SubAbility$ DBMayPlay\n"
               "SVar:DBMayPlay:DB$ Animate | Defined$ Remembered | staticAbilities$ StPlay | Duration$ Permanent | "
               "SubAbility$ DBCleanup\n"
               "SVar:StPlay:Mode$ Continuous | MayPlay$ True | EffectZone$ Exile | Affected$ Card.Self+nonLand | "
               "AffectedZone$ Exile | CheckSVar$ YouCastThisTurn | Description$ x\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
               "SVar:YouCastThisTurn:Count$ThisTurnCast_Card.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Grove", "main");
        deck.addCard("Test Spell", "main");
        deck.addCard("Test Exiler", "main");
        deck.addCard("Test Upkeeper", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81036MonkClassExileMayplayTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

/// Every blocking reason of one script, read through the same support check the coverage report uses.
QStringList reasonsOf(const QString &script)
{
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("probe"), script);
    const auto loaded = library.load(QStringLiteral("probe"));
    if (!loaded || loaded->faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons;
    const rules::FaceSupport support = rules::checkSupport(loaded->faces.first());
    reasons.append(support.vetoReasons);
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.removeDuplicates();
    return reasons;
}

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// An activated Animate that grants the line @p staticLine to @p target ("Defined$ Remembered" after a Dig to exile,
/// or a targeted creature on the battlefield).
QString animateScript(const QString &staticLine, bool targeted)
{
    return QStringLiteral("Name:Probe\nManaCost:1\nTypes:Instant\n") +
           (targeted ? QStringLiteral("A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StPlay | "
                                      "Duration$ Permanent\n")
                     : QStringLiteral("A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | "
                                      "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBMayPlay\n"
                                      "SVar:DBMayPlay:DB$ Animate | Defined$ Remembered | staticAbilities$ StPlay | "
                                      "Duration$ Permanent | SubAbility$ DBCleanup\n"
                                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")) +
           QStringLiteral("SVar:StPlay:") + staticLine +
           QStringLiteral("\nSVar:Cast:Count$ThisTurnCast_Card.YouCtrl\n");
}

TEST(T81036MonkClassSupport, RealMonkClassScriptHasNoBlockingReason)
{
    const QString script = realScript("m/monk_class.txt");
    if (script.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(reasonsOf(script).join(QLatin1Char(',')), QString());
}

TEST(T81036MonkClassSupport, GatedGrantOnABattlefieldCreatureStaysRefused)
{
    const QString line = QStringLiteral("Mode$ Continuous | MayPlay$ True | EffectZone$ Battlefield | "
                                        "Affected$ Card.Self+nonLand | AffectedZone$ Battlefield | "
                                        "CheckSVar$ Cast");
    EXPECT_TRUE(reasonsOf(animateScript(line, true)).join(QLatin1Char(',')).contains("grants:staticAbilities.MayPlay"));
}

TEST(T81036MonkClassSupport, UnreadableGateStaysRefused)
{
    const QString line = QStringLiteral("Mode$ Continuous | MayPlay$ True | EffectZone$ Exile | "
                                        "Affected$ Card.Self+nonLand | AffectedZone$ Exile | "
                                        "CheckSVar$ NoSuchSVar");
    EXPECT_TRUE(
        reasonsOf(animateScript(line, false)).join(QLatin1Char(',')).contains("grants:staticAbilities.MayPlay"));
    const QString readable = QStringLiteral("Mode$ Continuous | MayPlay$ True | EffectZone$ Exile | "
                                            "Affected$ Card.Self+nonLand | AffectedZone$ Exile | CheckSVar$ Cast");
    EXPECT_EQ(reasonsOf(animateScript(readable, false)).join(QLatin1Char(',')), QString());
}

TEST(T81036MonkClassSupport, UngatedExileGrantStaysRefused)
{
    const QString line = QStringLiteral("Mode$ Continuous | MayPlay$ True | EffectZone$ Exile | "
                                        "Affected$ Card.Self+nonLand | AffectedZone$ Exile");
    EXPECT_TRUE(
        reasonsOf(animateScript(line, false)).join(QLatin1Char(',')).contains("grants:staticAbilities.MayPlay"));
}

class T81036RuntimeTest : public T81036MonkClassExileMayplayTest
{
protected:
    /// Moves @p card (any zone of @p player) to the top of the library.
    void toTop(Server_Player *player, Server_Card *card)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, from, {&move}, zone(player, ZoneNames::DECK), 0, 0), Response::RespOk);
    }

    /// Activates the exiler's ability 0 and resolves it, with @p top on top of the library.
    Server_Card *exileTopOf(Server_Player *player, Server_Card *exiler, Server_Card *top)
    {
        toTop(player, top);
        Command_ActivateAbility cmd;
        cmd.set_card_id(exiler->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        EXPECT_FALSE(stack.isEmpty());
        if (stack.isEmpty()) {
            return nullptr;
        }
        GameEventStorage ges2;
        EXPECT_EQ(resolve(player, stack.last(), ges2), Response::RespOk) << noticeText(ges2).toStdString();
        return top;
    }

    bool exilePlayable(int playerId, const Server_Card *card)
    {
        for (const serverrules::PlayPermission &p : serverrules::playPermissionsOf(game, server.library, playerId)) {
            if (p.cardId == card->getId() && p.zone == QLatin1String(ZoneNames::EXILE)) {
                return true;
            }
        }
        return false;
    }

    /// Casts @p card from @p fromZone to the stack through a real move command.
    Response::ResponseCode castFrom(Server_Player *player, Server_Card *card, const char *fromZone)
    {
        Command_MoveCard cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(fromZone);
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::STACK);
        cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdMoveCard(cmd, rc, ges);
    }

    /// Casts a Test Spell from hand (a real cast, recorded for ThisTurnCast).
    void castAnotherSpell()
    {
        Server_Card *spell = put(players[0], "Test Spell", ZoneNames::HAND);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(castFrom(players[0], spell, ZoneNames::HAND), Response::RespOk);
        ASSERT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
    }
};

TEST_F(T81036RuntimeTest, PermissionExistsOnlyWhileASpellWasCastThisTurn)
{
    startGame();
    Server_Card *exiler = put(players[0], "Test Exiler");
    Server_Card *bear = exileTopOf(players[0], exiler, put(players[0], "Test Bear", ZoneNames::HAND));
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_FALSE(exilePlayable(0, bear)) << "no other spell was cast this turn";
    castAnotherSpell();
    EXPECT_TRUE(exilePlayable(0, bear));
    EXPECT_FALSE(exilePlayable(1, bear)) << "only its owner may cast it";
    game->setActivePlayer(1); // the turn ends: nothing was cast in the new one
    EXPECT_FALSE(exilePlayable(0, bear));
    castAnotherSpell();
    EXPECT_TRUE(exilePlayable(0, bear)) << "the grant is permanent; the gate is judged afresh each time";
}

TEST_F(T81036RuntimeTest, TheExiledCardIsCastOnlyAfterAnotherSpellAndLandsOnTheStack)
{
    startGame();
    Server_Card *exiler = put(players[0], "Test Exiler");
    Server_Card *bear = exileTopOf(players[0], exiler, put(players[0], "Test Bear", ZoneNames::HAND));
    ASSERT_NE(bear, nullptr);
    const int life = players[0]->getLifeTotal();
    EXPECT_FALSE(exilePlayable(0, bear)) << "no other spell was cast yet";
    castAnotherSpell();
    ASSERT_TRUE(exilePlayable(0, bear));
    ASSERT_EQ(castFrom(players[0], bear, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bear, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(bear->getCounters().size(), 0);
}

TEST_F(T81036RuntimeTest, UpkeepTriggerExilesACardCastableOnlyAfterAnotherSpell)
{
    startGame();
    put(players[0], "Test Upkeeper");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    toTop(players[0], bear);
    game->setActivePlayer(0);
    game->setActivePhase(1); // upkeep
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.last(), ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_FALSE(exilePlayable(0, bear));
    // A move out of your own exile is a free manual move on this server (only another player's cards are gated by
    // isPermittedPlay), so "not yet castable" is judged by the play-permission list, as for every own-zone grant.
    castAnotherSpell();
    EXPECT_TRUE(exilePlayable(0, bear));
    ASSERT_EQ(castFrom(players[0], bear, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(T81036RuntimeTest, ALandExiledThisWayIsNeverPlayable)
{
    startGame();
    Server_Card *exiler = put(players[0], "Test Exiler");
    Server_Card *grove = exileTopOf(players[0], exiler, put(players[0], "Test Grove", ZoneNames::HAND));
    ASSERT_NE(grove, nullptr);
    ASSERT_EQ(grove->getZone()->getName(), QString(ZoneNames::EXILE));
    castAnotherSpell();
    EXPECT_FALSE(exilePlayable(0, grove));
}

TEST_F(T81036RuntimeTest, PermissionEndsWhenTheCardLeavesExile)
{
    startGame();
    Server_Card *exiler = put(players[0], "Test Exiler");
    Server_Card *bear = exileTopOf(players[0], exiler, put(players[0], "Test Bear", ZoneNames::HAND));
    ASSERT_NE(bear, nullptr);
    castAnotherSpell();
    ASSERT_TRUE(exilePlayable(0, bear));
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::EXILE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    Server_Card *again = nullptr;
    GameEventStorage ges2;
    CardToMove back;
    back.set_card_id(bear->getId());
    ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::HAND), {&back}, zone(players[0], ZoneNames::EXILE),
                                   0, 0),
              Response::RespOk);
    for (Server_Card *card : zone(players[0], ZoneNames::EXILE)->getCards()) {
        again = card;
    }
    ASSERT_NE(again, nullptr);
    EXPECT_FALSE(exilePlayable(0, again)) << "a new object (CR 400.7) has no grant";
    // The animate buff of a card that left exile is dropped by the next recompute (the TABLE path keeps no
    // keptOnZoneChanges check; refreshEnteredFacts recomputes on enter in a real game), so recompute by hand.
    GameEventStorage ges3;
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(T81036RuntimeTest, UndoRemovesTheGrantAndReturnsTheCard)
{
    startGame();
    Server_Card *exiler = put(players[0], "Test Exiler");
    Server_Card *bear = exileTopOf(players[0], exiler, put(players[0], "Test Bear", ZoneNames::HAND));
    ASSERT_NE(bear, nullptr);
    castAnotherSpell();
    ASSERT_TRUE(exilePlayable(0, bear));
    GameEventStorage ges;
    // the spell cast above sits on the stack and was not a resolve: undo the exiler's resolve directly
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_NE(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_FALSE(exilePlayable(0, bear));
}

} // namespace
