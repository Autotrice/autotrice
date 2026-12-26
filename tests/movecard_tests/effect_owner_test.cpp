/** @file effect_owner_test.cpp
 *  @brief CE7: EffectOwner read as a player reference (26 cards)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"ctrl", "Name:Test Ctrl\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | EffectOwner$ "
             "TargetedController | Duration$ Permanent | StaticAbilities$ Pump\n"
             "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"sweep", "Name:Test Sweep\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | EffectOwner$ Player.Opponent | "
              "Duration$ Permanent | StaticAbilities$ Pump\n"
              "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"until", "Name:Test Until\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | EffectOwner$ "
              "TargetedOwner | Duration$ UntilYourNextTurn | StaticAbilities$ Pump\n"
              "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"fact", "Name:Test Fact\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | EffectOwner$ TriggeredPlayer | "
             "Duration$ Permanent | StaticAbilities$ Pump\n"
             "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"doctor", "Name:Test Doctor\nManaCost:1 W\nTypes:Instant\n"
               "A:SP$ Draw | Defined$ Player | RememberDrawn$ True | NumCards$ 1 | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | EffectOwner$ RememberedOwner.Opponent | RememberObjects$ You | "
               "StaticAbilities$ STCantAttack | Duration$ UntilTheEndOfYourNextTurn | SubAbility$ DBCleanup\n"
               "SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ "
               "Player.IsRemembered,Permanent.RememberedPlayerCtrl | Description$ x\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"suspend", "Name:Test Suspend\nManaCost:1 R W\nTypes:Instant\n"
                "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | Imprint$ True | "
                "SubAbility$ DBEffect\n"
                "SVar:DBEffect:DB$ Effect | StaticAbilities$ Pump | Duration$ UntilTheEndOfYourNextTurn | "
                "EffectOwner$ ImprintedOwner\n"
                "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"suspendopp", "Name:Test Suspend Opp\nManaCost:1 R W\nTypes:Instant\n"
                   "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | Imprint$ True | "
                   "SubAbility$ DBEffect\n"
                   "SVar:DBEffect:DB$ Effect | StaticAbilities$ Pump | Duration$ UntilTheEndOfYourNextTurn | "
                   "EffectOwner$ ImprintedOwner.Opponent\n"
                   "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"suspendreal",
     "Name:Test Suspend Real\nManaCost:1 R W\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | ThisDefinedAndTgts$ TopOfLibrary | Destination$ Exile | "
     "RememberChanged$ True | SubAbility$ DBRepeatEach\n"
     "SVar:DBRepeatEach:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ Remembered | RepeatSubAbility$ DBEffect | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ SusPlay | Duration$ UntilTheEndOfYourNextTurn | ExileOnMoved$ Exile | "
     "RememberObjects$ Imprinted | EffectOwner$ ImprintedOwner\n"
     "SVar:SusPlay:Mode$ Continuous | Affected$ Card.IsRemembered | MayPlay$ True | MayPlayPlayer$ CardOwner | "
     "AffectedZone$ Exile | Description$ x\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"sanctum", "Name:Test Sanctum Mother\nManaCost:1 G U R\nTypes:Creature Human\nPT:4/2\n"
                "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
                "TrigRepeatEach\n"
                "SVar:TrigRepeatEach:DB$ RepeatEach | RepeatSubAbility$ DBToken | RepeatPlayers$ Player | "
                "ChangeZoneTable$ True | RepeatOptionalForEachPlayer$ True | SubAbility$ DBEffect\n"
                "SVar:DBToken:DB$ Token | TokenScript$ sanctum | TokenTapped$ True | TokenOwner$ Player.IsRemembered | "
                "RememberTokens$ True\n"
                "SVar:DBEffect:DB$ Effect | EffectOwner$ RememberedOwner.Opponent | RememberObjects$ You | "
                "StaticAbilities$ STCantAttack | Duration$ UntilTheEndOfYourNextTurn | SubAbility$ DBCleanup\n"
                "SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ Player.IsRemembered | "
                "Description$ x\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ctrl", "Test Sweep", "Test Until", "Test Fact", "Test Doctor", "Test Suspend"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectOwnerTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *card)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(card->getZone()->getName().toStdString());
        cmd.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(EffectOwnerTest, TheControllerOfTheTargetedCardControlsTheEffectAndUndoTakesItBack)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Ctrl", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].controllerId, players[1]->getPlayerId());
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(theirs->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0], ges2), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectOwnerTest, EachOpponentGetsOneEntryAndUndoRemovesAll)
{
    startGame();
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *c = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    QSet<int> owners;
    for (const auto &e : game->getEffectStatics()) {
        owners.insert(e.controllerId);
    }
    EXPECT_EQ(owners, (QSet<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(b->getPT(), QString("3/3"));
    EXPECT_EQ(c->getPT(), QString("3/3"));
    EXPECT_EQ(mine->getPT(), QString("2/2"));
    ASSERT_EQ(undoResolve(players[0], ges2), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectOwnerTest, UntilYourNextTurnIsReadForTheOwner)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Until", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].controllerId, players[1]->getPlayerId());
    EXPECT_EQ(game->getEffectStatics()[0].duration.kind, serverrules::Duration::Kind::UntilPlayerTurn);
    EXPECT_EQ(game->getEffectStatics()[0].duration.playerId, players[1]->getPlayerId());
}

TEST_F(EffectOwnerTest, ATriggerEventPlayerWithoutATriggerRefusesAndChangesNothing)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Fact", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(refusalOf(ges).isEmpty());
}

TEST_F(EffectOwnerTest, ImprintedOwnerIsCleanAndRememberedOwnerOpponentOfYouStaysReportedInCoverage)
{
    const auto reasonsOf = [this](const char *name) {
        QStringList all;
        const auto lookup = server.library.find(QString::fromLatin1(name));
        EXPECT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[0]).abilities) {
            all += ability.reasons;
        }
        return all;
    };
    EXPECT_FALSE(reasonsOf("Test Suspend").contains(QStringLiteral("param:Effect.EffectOwner")));
    // The owner set would be every opponent, not only those who drew: stays refused.
    EXPECT_TRUE(reasonsOf("Test Doctor").contains(QStringLiteral("param:Effect.EffectOwner")));
}

TEST_F(EffectOwnerTest, ImprintedOwnerOpponentIsCleanTheRealSuspendShapeIsCleanAndTheRealZagorkaShapeStaysRefused)
{
    const auto reasonsOf = [this](const char *name) {
        QStringList all;
        const auto lookup = server.library.find(QString::fromLatin1(name));
        EXPECT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[0]).abilities) {
            all += ability.reasons;
        }
        return all;
    };
    EXPECT_FALSE(reasonsOf("Test Suspend Opp").contains(QStringLiteral("param:Effect.EffectOwner")));
    EXPECT_TRUE(reasonsOf("Test Suspend Opp").isEmpty()) << reasonsOf("Test Suspend Opp").join(',').toStdString();
    EXPECT_TRUE(reasonsOf("Test Sanctum Mother").contains(QStringLiteral("param:Effect.EffectOwner")));
    // The real Suspend Aggression shape (ChangeZone, then RepeatEach UseImprinted) is clean for the owner.
    EXPECT_FALSE(reasonsOf("Test Suspend Real").contains(QStringLiteral("param:Effect.EffectOwner")));
}

TEST_F(EffectOwnerTest, TheRememberedYouOwnerFormCreatesNoEffectAtPlay)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Doctor", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    // Only the owner-less Effect link is dropped; the chain's Draw (a separate supported link) still ran.
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
}

TEST_F(EffectOwnerTest, TheImprintedCardsOwnerOwnsTheEffectAndUndoRemovesIt)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Suspend", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getEffectStatics()[0].controllerId, players[1]->getPlayerId());
    GameEventStorage ges2;
    ASSERT_EQ(undoResolve(players[0], ges2), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
