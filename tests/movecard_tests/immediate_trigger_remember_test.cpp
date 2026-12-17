/** @file immediate_trigger_remember_test.cpp
 *  @brief ImmediateTrigger `RememberObjects$ Remembered|RememberedCard`: the reflexive trigger carries the remembered
 *         cards' mana value for `TriggerRemembered$CardManaCost`, including undo. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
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
    {"recycler", "Name:Test Recycler\n"
                 "ManaCost:U\n"
                 "Types:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                 "RememberChanged$ True | SubAbility$ DBImm\n"
                 "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                 "RememberObjects$ Remembered | Execute$ TrigDmg | SubAbility$ DBCleanup\n"
                 "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                 "SVar:X:TriggerRemembered$CardManaCost\n"},
    {"powerer", "Name:Test Powerer\n"
                "ManaCost:U\n"
                "Types:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Creature.YouOwn | "
                "RememberChanged$ True | SubAbility$ DBImm\n"
                "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                "RememberObjects$ Remembered | Execute$ TrigDmg | SubAbility$ DBCleanup\n"
                "SVar:TrigDmg:DB$ GainLife | LifeAmount$ X\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:TriggerRemembered$CardPower\n"},
    {"returner", "Name:Test Returner\n"
                 "ManaCost:U\n"
                 "Types:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                 "RememberChanged$ True | SubAbility$ DBImm\n"
                 "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                 "RememberObjects$ Remembered | Execute$ TrigBack | SubAbility$ DBCleanup\n"
                 "SVar:TrigBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"target_returner", "Name:Test Target Returner\n"
                        "ManaCost:U\n"
                        "Types:Sorcery\n"
                        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                        "SubAbility$ DBImm\n"
                        "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ Targeted | Execute$ TrigBack\n"
                        "SVar:TrigBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand\n"},
    {"lki_biter", "Name:Test Lki Biter\n"
                  "ManaCost:U\n"
                  "Types:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                  "RememberChanged$ True | SubAbility$ DBImm\n"
                  "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ RememberedLKI | ConditionPresent$ Card | "
                  "RememberObjects$ RememberedLKI | Execute$ TrigGain | SubAbility$ DBCleanup\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:TriggerRemembered$CardManaCost\n"},
    {"cheap_bolt", "Name:Test Cheap Bolt\n"
                   "ManaCost:1 R\n"
                   "Types:Instant\n"
                   "A:SP$ GainLife | LifeAmount$ 3\n"},
    {"bear", "Name:Test Bear\n"
             "ManaCost:1 G\n"
             "Types:Creature Bear\n"
             "PT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Recycler", "Test Returner", "Test Powerer", "Test Cheap Bolt",
                             "Test Target Returner", "Test Lki Biter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ImmediateTriggerRememberTest : public ::testing::Test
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
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(destZoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                return dest->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *c : stack->getCards()) {
            if (c->getName() == name && !c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    static int drawArrow(Server_Player *caster,
                         const Server_Card *from,
                         Server_Player *targetPlayer,
                         const QString &targetZone,
                         const Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone.toStdString());
        cmd.set_target_card_id(targetCard->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static void clearArrows(Server_Player *caster)
    {
        QList<int> ids;
        for (Server_Arrow *a : caster->getArrows()) {
            ids.append(a->getId());
        }
        for (int id : ids) {
            Command_DeleteArrow cmd;
            cmd.set_arrow_id(id);
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(caster->cmdDeleteArrow(cmd, rc, ges), Response::RespOk);
        }
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static int lifeOf(const Server_Player *p)
    {
        return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesRememberedManaValueAndUndoWithdraws)
{
    Server_Player *p0 = players[0];
    Server_Card *recycler = moveFromDeck(p0, QStringLiteral("Test Recycler"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(recycler, nullptr);
    ASSERT_NE(bolt, nullptr);

    Server_Card *spell = castFromHand(p0, recycler);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);

    Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
    Server_Card *reflex = nullptr;
    for (Server_Card *c : stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflex = c;
        }
    }
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedTriggerSvar(), QLatin1String("TrigDmg"));
    EXPECT_EQ(reflex->getOfferedEventCmc(), 2);

    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    for (Server_Card *c : stack->getCards()) {
        EXPECT_NE(c->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    }
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheRememberedCardToItsOwnChain)
{
    Server_Player *p0 = players[0];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Returner"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(returner, nullptr);
    ASSERT_NE(bolt, nullptr);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);

    Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
    Server_Card *reflex = nullptr;
    for (Server_Card *c : stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflex = c;
        }
    }
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->isRememberedKnown());
    ASSERT_EQ(reflex->getRememberedCards().size(), 1);
    EXPECT_EQ(reflex->getRememberedCards().first(), bolt);

    GameEventStorage ges2;
    const auto code = resolveCard(p0, reflex, ges2);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerReadsTheCarriedCardsPower)
{
    Server_Player *p0 = players[0];
    Server_Card *powerer = moveFromDeck(p0, QStringLiteral("Test Powerer"), ZoneNames::HAND);
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(powerer, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = castFromHand(p0, powerer);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bear);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);

    Server_Card *reflex = nullptr;
    for (Server_Card *c : p0->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflex = c;
        }
    }
    ASSERT_NE(reflex, nullptr);
    const int before = p0->getLifeTotal();
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(p0->getLifeTotal(), before + 2); // the exiled bear's power, read by the reflexive trigger
}

namespace
{
Server_Card *reflexiveOnStack(Server_Player *p)
{
    for (Server_Card *c : p->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            return c;
        }
    }
    return nullptr;
}
} // namespace

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheParentTargetAndRereadsItAtResolve)
{
    Server_Player *p0 = players[0];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Target Returner"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(returner, nullptr);
    ASSERT_NE(bolt, nullptr);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);

    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->isRememberedKnown());
    ASSERT_EQ(reflex->getRememberedCards().size(), 1);
    EXPECT_EQ(reflex->getRememberedCards().first(), bolt);

    // Undo withdraws the reflexive trigger with the rest of the resolve.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(reflexiveOnStack(p0), nullptr);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerResolvesTheCarriedTarget)
{
    Server_Player *p0 = players[0];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Target Returner"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesRememberedLkiManaValue)
{
    Server_Player *p0 = players[0];
    Server_Card *biter = moveFromDeck(p0, QStringLiteral("Test Lki Biter"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *spell = castFromHand(p0, biter);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedEventCmc(), 2);
    const int before = p0->getLifeTotal();
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(p0->getLifeTotal(), before + 2);
}

TEST_F(ImmediateTriggerRememberTest, SupportCheckAcceptsTheOtherCarriedForms)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QString key = QStringLiteral("param:ImmediateTrigger.RememberObjects");
    const QMap<QString, QString> reads{{"Go", "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand"}};
    for (const char *rem : {"Targeted", "ParentTarget", "TriggeredAttackerLKICopy", "TriggeredAttacker"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_FALSE(reasons(line.constData(), reads).contains(key)) << rem;
    }
    // A carried object that the server does not hold (a player, a sacrificed card) stays manual when the chain reads
    // it.
    for (const char *rem : {"TargetedPlayer", "ChosenPlayer", "Sacrificed", "Discarded", "TriggeredCard"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_TRUE(reasons(line.constData(), reads).contains(key)) << rem;
    }
    // Facts of the carried cards are read for the targeted forms as well, but only the listed ones.
    QMap<QString, QString> mana{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X"},
                                {"X", "TriggerRemembered$CardManaCost"}};
    EXPECT_FALSE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted", mana).contains(key));
    mana["X"] = "TriggerRemembered$CardCounters.P1P1";
    EXPECT_TRUE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted", mana).contains(key));
}

TEST_F(ImmediateTriggerRememberTest, SupportCheckAcceptsOnlyTheManaValueRead)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QString key = QStringLiteral("param:ImmediateTrigger.RememberObjects");
    const char *line = "DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                       "Execute$ Go | RememberObjects$ Remembered";
    QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X"},
                                 {"X", "TriggerRemembered$CardManaCost"}};
    EXPECT_FALSE(reasons(line, svars).contains(key));
    svars["X"] = "TriggerRemembered$CardPower";
    EXPECT_FALSE(reasons(line, svars).contains(key)); // the carried cards' facts are read from the offer
    svars["X"] = "TriggerRemembered$CardCounters.P1P1";
    EXPECT_TRUE(reasons(line, svars).contains(key));
    svars["X"] = "TriggerRemembered$CardManaCost";
    svars["Go"] = "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand";
    EXPECT_FALSE(reasons(line, svars).contains(key)); // the carried cards are read back as Remembered
    EXPECT_FALSE(reasons("DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                         "Execute$ Go | RememberObjects$ RememberedLKI",
                         svars)
                     .contains(key)); // RememberedLKI is carried like Remembered (DR2j)
    svars["Go"] = "DB$ ChangeZone | Defined$ IsRemembered | Destination$ Hand";
    EXPECT_TRUE(reasons(line, svars).contains(key));
    svars["Go"] = "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand";
    svars["Go"] = "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X";
    EXPECT_TRUE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Remembered", svars).contains(key));
}

} // namespace
