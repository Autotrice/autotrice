/** @file t8_956_effect_cantbecast_same_name_as_bounced_target_test.cpp
 *  @brief `RememberObjects$ Targeted & TargetedOwner` with a `CantBeCast | ValidCard$ Card.nonLand+sharesNameWith
 *         RememberedLKI | Caster$ Player.IsRemembered` static (Reflector Mage): the bounced target's owner can't cast a
 *         spell with the target's name until the source controller's next turn. Other Targeted + owner shapes stay
 *         refused.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

// The Reflector Mage lines, as a sorcery so the test needs no trigger offer.
const char *kBounce =
    "Name:Test Reflect\nManaCost:1 W\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | ValidTgts$ Creature.OppCtrl | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBEffect | "
    "SpellDescription$ x\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ Targeted & TargetedOwner | StaticAbilities$ CantCast | "
    "Duration$ UntilYourNextTurn\n"
    "SVar:CantCast:Mode$ CantBeCast | ValidCard$ Card.nonLand+sharesNameWith RememberedLKI | Caster$ "
    "Player.IsRemembered | Description$ x\n";

const char *kPlay[][2] = {
    {"reflect", kBounce},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"other", "Name:Test Other\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reflect", "Test Bear", "Test Other", "Test Goblin"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Other", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

bool anyContains(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}

TEST(CantCastSameNameAsBounced, SupportCheckAcceptsOnlyTheNameBarShape)
{
    const QStringList ok = faceReasons(QString::fromUtf8(kBounce));
    EXPECT_FALSE(anyContains(ok, QStringLiteral("RememberObjects"))) << ok.join(", ").toStdString();

    // The same pair without a name-sharing static stays refused.
    QString other = QString::fromUtf8(kBounce);
    other.replace(QStringLiteral("Card.nonLand+sharesNameWith RememberedLKI"), QStringLiteral("Card.sameName"));
    EXPECT_TRUE(anyContains(faceReasons(other), QStringLiteral("RememberObjects")));

    // `TargetedOrController` is not the owner pair: it stays refused.
    QString controller = QString::fromUtf8(kBounce);
    controller.replace(QStringLiteral("Targeted & TargetedOwner"), QStringLiteral("Targeted & TargetedOrController"));
    EXPECT_TRUE(anyContains(faceReasons(controller), QStringLiteral("RememberObjects")));
}

class BounceNameTest : public ::testing::Test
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
        for (const auto &[path, text] : kPlay) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    /// players[0] casts the bounce at @p target (on the table) and resolves it.
    void bounce(Server_Card *target)
    {
        Server_Card *spell = put(players[0], QStringLiteral("Test Reflect"), ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    QString refusal(Server_Player *caster, Server_Card *spell)
    {
        return serverrules::castRestriction(game, server.library, caster->getPlayerId(), spell, ZoneNames::HAND, false);
    }
};

TEST_F(BounceNameTest, TheOwnerCantCastTheBouncedNameButCanCastOthers)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bounce(bear);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(refusal(players[1], bear).isEmpty()) << "the returned card itself can't be recast";
    Server_Card *another = put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(another, nullptr);
    EXPECT_FALSE(refusal(players[1], another).isEmpty());
    Server_Card *other = put(players[1], QStringLiteral("Test Other"), ZoneNames::HAND);
    ASSERT_NE(other, nullptr);
    EXPECT_TRUE(refusal(players[1], other).isEmpty());
    // Another player (and the Mage's controller) casts the name freely.
    Server_Card *thirdBear = put(players[2], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *ownBear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(thirdBear, nullptr);
    ASSERT_NE(ownBear, nullptr);
    EXPECT_TRUE(refusal(players[2], thirdBear).isEmpty());
    EXPECT_TRUE(refusal(players[0], ownBear).isEmpty());
}

TEST_F(BounceNameTest, TheBarEndsAtTheControllersNextTurn)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bounce(bear);
    game->setActivePlayer(1);
    EXPECT_FALSE(refusal(players[1], bear).isEmpty());
    game->setActivePlayer(0);
    EXPECT_TRUE(refusal(players[1], bear).isEmpty());
}

TEST_F(BounceNameTest, ABouncedTokensNameIsAlsoBarred)
{
    startGame();
    GameEventStorage ges;
    Server_Card *token = players[1]->createTokenCard(zone(players[1], ZoneNames::TABLE), {"Test Goblin", QString()}, 0,
                                                     0, QString(), true, ges, false, QString(), QStringLiteral("1/1"));
    ASSERT_NE(token, nullptr);
    token->setTokenScript("goblin");
    bounce(token);
    Server_Card *goblin = put(players[1], QStringLiteral("Test Goblin"), ZoneNames::HAND);
    ASSERT_NE(goblin, nullptr);
    EXPECT_FALSE(refusal(players[1], goblin).isEmpty());
    Server_Card *other = put(players[1], QStringLiteral("Test Other"), ZoneNames::HAND);
    ASSERT_NE(other, nullptr);
    EXPECT_TRUE(refusal(players[1], other).isEmpty());
}

TEST_F(BounceNameTest, UndoLiftsTheBar)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bounce(bear);
    ASSERT_FALSE(refusal(players[1], bear).isEmpty());
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_TRUE(refusal(players[1], bear).isEmpty());
}

TEST_F(BounceNameTest, AFaceDownPermanentIsBouncedAndLocksNoName)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setFaceDown(true);
    bounce(bear);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
    Server_Card *anotherBear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *other = put(players[1], QStringLiteral("Test Other"), ZoneNames::HAND);
    ASSERT_NE(anotherBear, nullptr);
    ASSERT_NE(other, nullptr);
    EXPECT_TRUE(refusal(players[1], anotherBear).isEmpty()) << "a face-down permanent has no name to bar";
    EXPECT_TRUE(refusal(players[1], other).isEmpty());
}

TEST_F(BounceNameTest, ACopyIsBouncedAndLocksNoName)
{
    startGame();
    Server_Card *copy = put(players[1], QStringLiteral("Test Other"), ZoneNames::TABLE);
    ASSERT_NE(copy, nullptr);
    copy->setCopyOf(QStringLiteral("Test Bear"));
    bounce(copy);
    EXPECT_EQ(copy->getZone()->getName(), QString(ZoneNames::HAND));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(refusal(players[1], bear).isEmpty()) << "a copy's name isn't tracked here, so nothing is barred";
}

} // namespace
