/** @file t8_478_one_when_you_do_trigger_per_remembered_test.cpp
 *  @brief ImmediateTrigger `RememberEach$ True`: one reflexive offer per remembered object (a Token link's tokens),
 *         each carrying only its own object; none when nothing was remembered; undo takes the step and all its
 *         offers back as one unit; a token that left the battlefield leaves the returned card unattached.
 *         Made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library; a standalone movecard test defines it here.
RNG_Abstract *rng = nullptr;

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

// The three shapes of the slice: a Token step that remembers what it made, then a "when you do" trigger that reads
// one remembered object per offer. `Attach` shows which object each offer carries (the token goes onto the target).
const char *kScripts[][2] = {
    {"forger", "Name:Test Forger\n"
               "ManaCost:1\n"
               "Types:Sorcery\n"
               "A:SP$ Token | TokenScript$ tok_axe | TokenOwner$ You | RememberOriginalTokens$ True | "
               "SubAbility$ DBImm\n"
               "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Remembered$Amount | RememberObjects$ Remembered | "
               "RememberEach$ True | Execute$ TrigAttach | SubAbility$ DBCleanup\n"
               "SVar:TrigAttach:DB$ Attach | Object$ DelayTriggerRememberedLKI | ValidTgts$ Creature.YouCtrl\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"twin_forger", "Name:Test Twin Forger\n"
                    "ManaCost:1\n"
                    "Types:Sorcery\n"
                    "A:SP$ Token | TokenAmount$ 2 | TokenScript$ tok_axe | TokenOwner$ You | "
                    "RememberOriginalTokens$ True | SubAbility$ DBImm\n"
                    "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Remembered$Amount | RememberObjects$ "
                    "Remembered | RememberEach$ True | Execute$ TrigAttach | SubAbility$ DBCleanup\n"
                    "SVar:TrigAttach:DB$ Attach | Object$ DelayTriggerRememberedLKI | ValidTgts$ Creature.YouCtrl\n"
                    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"returner", "Name:Test Returner\n"
                 "ManaCost:1\n"
                 "Types:Sorcery\n"
                 "A:SP$ Token | TokenScript$ tok_axe | TokenOwner$ You | RememberOriginalTokens$ True | "
                 "SubAbility$ DBImm\n"
                 "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Remembered$Amount | RememberObjects$ Remembered | "
                 "RememberEach$ True | Execute$ TrigReturn | SubAbility$ DBCleanup\n"
                 "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                 "ValidTgts$ Equipment.YouOwn | SubAbility$ DBAttach\n"
                 "SVar:DBAttach:DB$ Attach | Object$ Targeted | Defined$ DelayTriggerRememberedLKI\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"halver", "Name:Test Halver\n"
               "ManaCost:2\n"
               "Types:Enchantment\n"
               "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Artifact.YouCtrl | ReplaceWith$ Half\n"
               "SVar:Half:DB$ ReplaceToken | Type$ Amount | Amount$ HalfDown\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Forger", "Test Twin Forger", "Test Returner", "Test Halver"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Blade", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RememberEachTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript(QStringLiteral("tok_axe"),
                                      QStringLiteral("Name:Test Axe\nManaCost:no cost\nTypes:Artifact Equipment\n"
                                                     "K:Equip:1\n"));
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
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

    static void moveBetween(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Card *castFromHand(Server_Player *player, Server_Card *card)
    {
        const QString name = card->getName();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
            if (c->getName() == name && !c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, Server_Card *card, QString *refusal = nullptr)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = caster->cmdResolveCard(cmd, rc, ges);
        if (refusal) {
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext) &&
                    event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                        Event_GameLogNotice::RESOLVE_REFUSED) {
                    *refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
                }
            }
        }
        return code;
    }

    static void expectResolves(Server_Player *caster, Server_Card *card)
    {
        QString refusal;
        ASSERT_EQ(resolveCard(caster, card, &refusal), Response::RespOk) << refusal.toStdString();
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static void drawArrow(Server_Player *caster,
                          Server_Card *from,
                          Server_Player *targetPlayer,
                          const QString &targetZone,
                          Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone.toStdString());
        if (targetCard) {
            cmd.set_target_card_id(targetCard->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static QList<Server_Card *> reflexiveOffers(Server_Player *player)
    {
        QList<Server_Card *> offers;
        for (Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
            if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
                offers.append(c);
            }
        }
        return offers;
    }

    static QList<Server_Card *> tokensNamed(Server_Player *player, const QString &name)
    {
        QList<Server_Card *> tokens;
        for (Server_Card *c : zone(player, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name && c->getTokenScript() == QLatin1String("tok_axe")) {
                tokens.append(c);
            }
        }
        return tokens;
    }
};

// One token: one remembered object, so one "when you do" offer, carrying that token.
TEST_F(RememberEachTest, OneTokenMakesOneOfferCarryingIt)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *bear = put(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *forger = put(p0, QStringLiteral("Test Forger"), ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(forger, nullptr);
    Server_Card *spell = castFromHand(p0, forger);
    ASSERT_NE(spell, nullptr);
    expectResolves(p0, spell);

    const QList<Server_Card *> offers = reflexiveOffers(p0);
    ASSERT_EQ(offers.size(), 1);
    const QList<Server_Card *> axes = tokensNamed(p0, QStringLiteral("Test Axe"));
    ASSERT_EQ(axes.size(), 1);
    ASSERT_EQ(offers[0]->getRememberedCards().size(), 1);
    EXPECT_EQ(offers[0]->getRememberedCards().first(), axes[0]);

    drawArrow(p0, offers[0], p0, ZoneNames::TABLE, bear);
    expectResolves(p0, offers[0]);
    EXPECT_EQ(axes[0]->getParentCard(), bear);
}

// Two tokens (a token doubler's worth): two offers, one per token, each carrying only its own token, each attaching
// to its own target. TriggerAmount$ Remembered$Amount is 2 but it must not multiply the offers again.
TEST_F(RememberEachTest, TwoTokensMakeTwoOffersEachWithItsOwnTokenAndTarget)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *bearA = put(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bearB = put(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *twin = put(p0, QStringLiteral("Test Twin Forger"), ZoneNames::HAND);
    ASSERT_NE(bearA, nullptr);
    ASSERT_NE(bearB, nullptr);
    ASSERT_NE(twin, nullptr);
    Server_Card *spell = castFromHand(p0, twin);
    ASSERT_NE(spell, nullptr);
    expectResolves(p0, spell);

    const QList<Server_Card *> offers = reflexiveOffers(p0);
    ASSERT_EQ(offers.size(), 2); // not one, and not one per token times the remembered amount
    ASSERT_EQ(tokensNamed(p0, QStringLiteral("Test Axe")).size(), 2);
    QList<Server_Card *> carriedA = offers[0]->getRememberedCards();
    QList<Server_Card *> carriedB = offers[1]->getRememberedCards();
    ASSERT_EQ(carriedA.size(), 1);
    ASSERT_EQ(carriedB.size(), 1);
    EXPECT_NE(carriedA.first(), carriedB.first());

    drawArrow(p0, offers[0], p0, ZoneNames::TABLE, bearA);
    drawArrow(p0, offers[1], p0, ZoneNames::TABLE, bearB);
    expectResolves(p0, offers[0]);
    expectResolves(p0, offers[1]);
    EXPECT_EQ(carriedA.first()->getParentCard(), bearA);
    EXPECT_EQ(carriedB.first()->getParentCard(), bearB);
}

// No token made (the doubler is a halver): nothing is remembered, so no "when you do" offer.
TEST_F(RememberEachTest, NoTokenMakesNoOffer)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *halver = put(p0, QStringLiteral("Test Halver"), ZoneNames::TABLE);
    Server_Card *forger = put(p0, QStringLiteral("Test Forger"), ZoneNames::HAND);
    ASSERT_NE(halver, nullptr);
    ASSERT_NE(forger, nullptr);
    Server_Card *spell = castFromHand(p0, forger);
    ASSERT_NE(spell, nullptr);
    expectResolves(p0, spell);

    EXPECT_TRUE(tokensNamed(p0, QStringLiteral("Test Axe")).isEmpty());
    EXPECT_TRUE(reflexiveOffers(p0).isEmpty());
}

// Undo takes back the step and every offer it made as one unit.
TEST_F(RememberEachTest, UndoTakesTheStepAndAllItsOffersBack)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *twin = put(p0, QStringLiteral("Test Twin Forger"), ZoneNames::HAND);
    ASSERT_NE(twin, nullptr);
    Server_Card *spell = castFromHand(p0, twin);
    ASSERT_NE(spell, nullptr);
    expectResolves(p0, spell);
    ASSERT_EQ(reflexiveOffers(p0).size(), 2);
    ASSERT_EQ(tokensNamed(p0, QStringLiteral("Test Axe")).size(), 2);

    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_TRUE(reflexiveOffers(p0).isEmpty());
    EXPECT_TRUE(tokensNamed(p0, QStringLiteral("Test Axe")).isEmpty());
}

// The token left the battlefield before the offer resolved: the carried object reads as gone, so the Equipment
// still comes back but is not attached to anything.
TEST_F(RememberEachTest, TokenGoneLeavesTheReturnedCardUnattached)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *blade = put(p0, QStringLiteral("Test Blade"), ZoneNames::GRAVE);
    Server_Card *returner = put(p0, QStringLiteral("Test Returner"), ZoneNames::HAND);
    ASSERT_NE(blade, nullptr);
    ASSERT_NE(returner, nullptr);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    expectResolves(p0, spell);

    const QList<Server_Card *> offers = reflexiveOffers(p0);
    ASSERT_EQ(offers.size(), 1);
    const QList<Server_Card *> axes = tokensNamed(p0, QStringLiteral("Test Axe"));
    ASSERT_EQ(axes.size(), 1);
    ASSERT_EQ(offers[0]->getRememberedCards().size(), 1);
    moveBetween(p0, axes[0], ZoneNames::TABLE, ZoneNames::GRAVE);

    drawArrow(p0, offers[0], p0, ZoneNames::GRAVE, blade);
    expectResolves(p0, offers[0]);
    EXPECT_TRUE(zone(p0, ZoneNames::TABLE)->getCards().contains(blade));
    EXPECT_EQ(blade->getParentCard(), nullptr);
}

// The support check reads RememberEach$ as a carried value of the same link, not an unread key.
TEST_F(RememberEachTest, SupportCheckReadsRememberEach)
{
    const QMap<QString, QString> svars{
        {"Go", "DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | Destination$ Hand"}};
    const QStringList reasons = rules::checkAbilityLink(
        rules::ScriptAbility::parse("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Remembered | "
                                    "RememberEach$ True"),
        false, &svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ImmediateTrigger.RememberEach")))
        << reasons.join(",").toStdString();
}

} // namespace
