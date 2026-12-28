/** @file train_t8_467_moved_cards_that_enter_with_a_lasting_test.cpp
 *  @brief Moved cards that enter with a lasting change: `StaticEffect$` on a `Defined$ ValidGraveyard` ChangeZone
 *  (Supper for Spiders) and on a Dig to the battlefield (Arbiter of the Ideal). Made-up scripts plus the real ones.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"supper",
     "Name:Test Supper\nManaCost:1 B\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ ValidGraveyard "
     "Creature.OppOwn+ThisTurnEnteredFrom_Battlefield | GainControl$ True | StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Artifact & Food | RemoveCardTypes$ True | "
     "RemoveSubTypes$ True | AddAbility$ FoodSac\n"
     "SVar:FoodSac:AB$ GainLife | Cost$ Sac<1/CARDNAME/this artifact> | Defined$ You | LifeAmount$ 3\n"},
    {"arbiter",
     "Name:Test Arbiter\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Dig | DigNum$ 1 | Reveal$ True | Optional$ True | ChangeValid$ Artifact,Creature,Land | "
     "DestinationZone$ Battlefield | LibraryPosition2$ 0 | WithCounters$ MANIFESTATION | StaticEffect$ Enchantment\n"
     "SVar:Enchantment:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment\n"},
    {"arbiterland",
     "Name:Test Arbiter Land\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Dig | DigNum$ 1 | Reveal$ True | Optional$ True | ChangeValid$ Land | "
     "DestinationZone$ Battlefield | LibraryPosition2$ 0 | WithCounters$ MANIFESTATION | StaticEffect$ Enchantment\n"
     "SVar:Enchantment:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment\n"},
    {"arbiterhand", "Name:Test Arbiter Hand\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ Dig | DigNum$ 1 | Optional$ True | ChangeValid$ Creature | DestinationZone$ Hand | "
                    "StaticEffect$ Enchantment\n"
                    "SVar:Enchantment:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
};

QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Supper", "Test Arbiter", "Test Arbiter Land", "Test Arbiter Hand"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Wolf", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class EnterLastingTest : public ::testing::Test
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
        rng = &testRng; // the grouped test's RNG_Abstract *rng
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

/// Moves the first card called @p name from @p from to @p to and returns it.
Server_Card *moveNamed(Server_Player *player, const QString &name, const char *from, const char *to)
{
    Server_CardZone *source = player->getZones().value(from);
    Server_CardZone *dest = player->getZones().value(to);
    const QList<Server_Card *> cards = source->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            const QList<Server_Card *> before = dest->getCards();
            CardToMove move;
            move.set_card_id(QLatin1String(from) == ZoneNames::DECK ? i : cards[i]->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
            for (Server_Card *moved : dest->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
    }
    ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
    return nullptr;
}

/// Puts a Test Bear on top of @p player's library.
void bearOnTop(Server_Player *player)
{
    Server_Card *bear = moveNamed(player, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(player->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
    ASSERT_EQ(deck->getCards().first()->getName(), QStringLiteral("Test Bear"));
}

bool isType(const Server_Game *game, const Server_Card *card, const QString &type, const QString &base)
{
    QStringList types{base};
    game->eotApplyTypes(card->getZone()->getPlayer()->getPlayerId(), card->getId(), types);
    return types.contains(type);
}

} // namespace

TEST_F(EnterLastingTest, SupportCheck)
{
    for (const QString name : {QStringLiteral("Test Supper"), QStringLiteral("Test Arbiter")}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(found);
        for (const rules::AbilitySupport &ability : rules::checkSupport(found.script->faces[found.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name.toStdString() << ": " << ability.reasons.join(',').toStdString();
        }
    }
    // StaticEffect$ on a Dig that does not end on the battlefield stays manual.
    const auto hand = server.library.find(QStringLiteral("Test Arbiter Hand"));
    ASSERT_TRUE(hand);
    const auto support = rules::checkSupport(hand.script->faces[hand.face]);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_FALSE(support.abilities.first().supported);
    EXPECT_TRUE(support.abilities.first().reasons.contains(QStringLiteral("param:Dig.StaticEffect")));
    for (const QString &file :
         {QStringLiteral("s/supper_for_spiders.txt"), QStringLiteral("a/arbiter_of_the_ideal.txt")}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            continue;
        }
        server.library.addScript(file.section('/', 1).section('.', 0, 0), text);
    }
    for (const QString name : {QStringLiteral("Supper for Spiders"), QStringLiteral("Arbiter of the Ideal")}) {
        const auto found = server.library.find(name);
        if (!found) {
            continue;
        }
        for (const rules::AbilitySupport &ability : rules::checkSupport(found.script->faces[found.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name.toStdString() << ": " << ability.reasons.join(',').toStdString();
        }
    }
}

TEST_F(EnterLastingTest, SupperReturnsThisTurnsDeadCreaturesAsFoodAndUndoesAsOne)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *deadA = moveNamed(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *deadB = moveNamed(players[2], "Test Wolf", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(deadA && deadB);
    const int idA = deadA->getId();
    const int idB = deadB->getId();
    moveNamed(players[1], "Test Bear", ZoneNames::TABLE, ZoneNames::GRAVE);
    moveNamed(players[2], "Test Wolf", ZoneNames::TABLE, ZoneNames::GRAVE);
    // An older card: it reached the graveyard without dying (from the library).
    Server_Card *old = moveNamed(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    ASSERT_NE(old, nullptr);
    const int oldId = old->getId();
    Server_Card *spell = moveNamed(p, "Test Supper", ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    for (Server_Card *card : table->getCards()) {
        EXPECT_TRUE(isType(game, card, QStringLiteral("Artifact"), QStringLiteral("Creature")));
        EXPECT_TRUE(isType(game, card, QStringLiteral("Food"), QStringLiteral("Creature")));
        EXPECT_FALSE(isType(game, card, QStringLiteral("Creature"), QStringLiteral("Creature")));
    }
    EXPECT_NE(players[1]->getZones().value(ZoneNames::GRAVE)->getCard(oldId), nullptr);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCard(idA), nullptr);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::GRAVE)->getCard(idB), nullptr);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    for (const auto &buff : game->getEotBuffs()) {
        EXPECT_NE(table->getCard(buff.targetCardId), nullptr) << "buff on card " << buff.targetCardId;
        EXPECT_EQ(buff.addAbilities, QStringList{QStringLiteral("FoodSac")});
    }
    // The granted ability: sacrifice this artifact, gain 3 life.
    const int life = p->getLifeTotal();
    Server_Card *food = table->getCards().first();
    Command_ActivateAbility act;
    act.set_card_id(food->getId());
    act.set_ability_key(
        QStringLiteral("A:%1:%2:Test Supper:FoodSac").arg(p->getPlayerId()).arg(food->getId()).toStdString());
    act.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage actGes;
    const Response::ResponseCode activated = p->cmdActivateAbility(act, rc, actGes);
    ASSERT_EQ(activated, Response::RespOk);
    Server_Card *onStack = p->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, onStack, resolved), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 3);
    ASSERT_EQ(undoResolve(p), Response::RespOk); // the ability's resolve (its sacrifice cost was paid on activation)
    EXPECT_EQ(p->getLifeTotal(), life);
}

TEST_F(EnterLastingTest, SupperUndoTakesBackTheMovesAndTheChange)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dead = moveNamed(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(dead, nullptr);
    const int id = dead->getId();
    moveNamed(players[1], "Test Bear", ZoneNames::TABLE, ZoneNames::GRAVE);
    Server_Card *spell = moveNamed(p, "Test Supper", ZoneNames::DECK, ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    (void)id;
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
    Server_Card *back = players[1]->getZones().value(ZoneNames::GRAVE)->getCards().first();
    EXPECT_TRUE(isType(game, back, QStringLiteral("Creature"), QStringLiteral("Creature")));
    EXPECT_FALSE(isType(game, back, QStringLiteral("Food"), QStringLiteral("Creature")));
}

TEST_F(EnterLastingTest, ArbiterAcceptedPickEntersWithCounterAsAnEnchantmentAndUndoes)
{
    startGame();
    Server_Card *spell = moveNamed(players[0], "Test Arbiter", ZoneNames::DECK, ZoneNames::STACK);
    bearOnTop(players[0]);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_NE(pendingId(), 0u);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *entered = table->getCards().first();
    EXPECT_EQ(entered->getId(), before.first());
    EXPECT_EQ(entered->getCounter(entered->counterIdForType("MANIFESTATION")), 1);
    EXPECT_TRUE(isType(game, entered, QStringLiteral("Enchantment"), QStringLiteral("Creature")));
    EXPECT_TRUE(isType(game, entered, QStringLiteral("Creature"), QStringLiteral("Creature")));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
    EXPECT_EQ(library(players[0]), before);
    EXPECT_FALSE(isType(game, players[0]->getZones().value(ZoneNames::DECK)->getCards().first(),
                        QStringLiteral("Enchantment"), QStringLiteral("Creature")));
}

TEST_F(EnterLastingTest, ArbiterDeclinedPickLeavesTheCardOnTopWithNoChange)
{
    startGame();
    Server_Card *spell = moveNamed(players[0], "Test Arbiter", ZoneNames::DECK, ZoneNames::STACK);
    bearOnTop(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_NE(pendingId(), 0u);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(library(players[0]), before);
    EXPECT_FALSE(isType(game, players[0]->getZones().value(ZoneNames::DECK)->getCards().first(),
                        QStringLiteral("Enchantment"), QStringLiteral("Creature")));
}

TEST_F(EnterLastingTest, ArbiterNonmatchingTopCardStaysPut)
{
    startGame();
    Server_Card *spell = moveNamed(players[0], "Test Arbiter Land", ZoneNames::DECK, ZoneNames::STACK);
    bearOnTop(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u) << "nothing matched, so nothing is offered";
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(library(players[0]), before);
}
