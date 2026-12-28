/** @file changezone_max_total_cmc_test.cpp
 *  @brief `MaxTotalTargetCMC$` on a targeted ChangeZone: the targets' total mana value at, under and over the limit
 * (over: nothing moves), no targets, X in a cost, a computed limit, undo, and the support check.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"imp", "Name:Test Imp\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"},
    {"xguy", "Name:Test XGuy\nManaCost:X R\nTypes:Creature Elemental\nPT:1/1\n"},
    {"rite", "Name:Test Rite\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
             "MaxTotalTargetCMC$ 3 | ValidTgts$ Creature.YouOwn\n"},
    {"computed", "Name:Test Computed\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
                 "MaxTotalTargetCMC$ X | ValidTgts$ Creature.YouOwn\nSVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rite", "Test Computed", "Test Imp", "Test XGuy", "Test Bear", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneMaxTotalCmcTest : public ::testing::Test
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
                QSet<const Server_Card *> before;
                for (const Server_Card *each : to->getCards()) {
                    before.insert(each);
                }
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *each : to->getCards()) { // a graveyard may take the new card at either end
                    if (!before.contains(each)) {
                        return each;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Casts @p spell at the @p targets: on the stack with one arrow each, then resolves it.
    Response::ResponseCode castAtAll(Server_Player *caster, const QString &spell, const QList<Server_Card *> &targets)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        for (Server_Card *target : targets) {
            EXPECT_EQ(arrow(caster, onStack, target), Response::RespOk);
        }
        lastSpell = onStack;
        return resolve(caster, onStack);
    }

    Server_Card *lastSpell = nullptr;

    static QString zoneOf(const Server_Card *card)
    {
        return card->getZone()->getName();
    }
};

} // namespace

TEST_F(ChangeZoneMaxTotalCmcTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                                                    "TargetMin$ 0 | TargetMax$ 3 | MaxTotalTargetCMC$ 3 | "
                                                    "ValidTgts$ Creature.YouOwn")),
              QStringList{});
    // An unreadable limit refuses.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ "
                                                       "Battlefield | ValidTgts$ Creature | MaxTotalTargetCMC$ Foo"))
                     .isEmpty());
    // Untargeted uses, ChangeZoneAll and other APIs stay manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                       "ChangeType$ Creature | MaxTotalTargetCMC$ 3"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | "
                                                       "ChangeType$ Creature | MaxTotalTargetCMC$ 3"))
                     .isEmpty());
    // #2413 made Destroy read the limit too (its arm enforces the cap before anything moves); Tap still doesn't.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Destroy | ValidTgts$ Creature | TargetMax$ 2 | "
                                                      "MaxTotalTargetCMC$ 3"))
                    .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Tap | ValidTgts$ Creature | TargetMax$ 2 | "
                                                       "MaxTotalTargetCMC$ 3"))
                     .isEmpty());
    // The sample scripts that use it.
    for (const char *name : {"Test Rite", "Test Computed"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
}

TEST_F(ChangeZoneMaxTotalCmcTest, TotalBelowAndAtTheLimitMoves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear);
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Rite"), {imp}), Response::RespOk); // 1 of 3
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Rite"), {bear}), Response::RespOk); // 2 of 3
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
}

TEST_F(ChangeZoneMaxTotalCmcTest, TotalExactlyAtTheLimitMoves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear);
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Rite"), {imp, bear}), Response::RespOk); // 1 + 2 = 3
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
}

TEST_F(ChangeZoneMaxTotalCmcTest, TotalOverTheLimitMovesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear && zombie);
    (void)castAtAll(p, QStringLiteral("Test Rite"), {imp, bear, zombie}); // 1 + 2 + 2 = 5
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::GRAVE));
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zoneOf(lastSpell), QString(ZoneNames::STACK)) << "refused: the spell stays on the stack";
}

TEST_F(ChangeZoneMaxTotalCmcTest, ZeroTargetsMovesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(bear);
    (void)castAtAll(p, QStringLiteral("Test Rite"), {});
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(ChangeZoneMaxTotalCmcTest, XInTheCostCountsAsZero)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *x = put(p, QStringLiteral("Test XGuy"), ZoneNames::GRAVE);    // X R = 1
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE); // 2
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);   // 1
    ASSERT_TRUE(x && bear && imp);
    // X R is worth 1 (X counts 0): 1 + 2 + 1 = 4 is over, 1 + 2 = 3 is at the limit.
    (void)castAtAll(p, QStringLiteral("Test Rite"), {x, bear, imp});
    EXPECT_EQ(zoneOf(x), QString(ZoneNames::GRAVE));
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Rite"), {x, bear}), Response::RespOk); // 1 + 2 = 3
    EXPECT_EQ(zoneOf(x), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
}

TEST_F(ChangeZoneMaxTotalCmcTest, UndoPutsEverythingBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear);
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Rite"), {imp, bear}), Response::RespOk);
    ASSERT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2);
}

TEST_F(ChangeZoneMaxTotalCmcTest, ComputedLimitIsWorkedOutAtResolve)
{
    startGame();
    Server_Player *p = players[0];
    // Two creatures on the battlefield: the limit X is 2.
    ASSERT_TRUE(put(p, QStringLiteral("Test Bear"), ZoneNames::TABLE));
    ASSERT_TRUE(put(p, QStringLiteral("Test Bear"), ZoneNames::TABLE));
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && zombie);
    (void)castAtAll(p, QStringLiteral("Test Computed"), {imp, zombie}); // 3 over 2
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::GRAVE));
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Computed"), {zombie}), Response::RespOk); // 2 of 2
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::TABLE));
}
