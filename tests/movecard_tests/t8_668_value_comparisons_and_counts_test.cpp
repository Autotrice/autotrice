/** @file t8_668_value_comparisons_and_counts_test.cpp
 *  @brief Values a selector compares against that the server has to record or carry: how many creatures convoked a
 *         spell (`Convoked$Amount`, Knight-Errant of Eos), and the power of the card a reflexive trigger carried
 *         (`TriggerRemembered$CardPower`, Grishnákh). Made-up cards in Forge syntax beside the real scripts.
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

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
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
    {"counter_knight", "Name:Test Counter Knight\n"
                       "ManaCost:4 W\n"
                       "Types:Creature Human Knight\n"
                       "PT:4/4\n"
                       "K:Convoke\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "Execute$ TrigGain\n"
                       "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                       "SVar:X:Convoked$Amount\n"},
    {"counter_loxodon", "Name:Test Counter Loxodon\n"
                        "ManaCost:4 W\n"
                        "Types:Creature Elephant\n"
                        "PT:4/4\n"
                        "K:Convoke\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                        "Execute$ TrigCounters\n"
                        "SVar:TrigCounters:DB$ PutCounter | Defined$ Convoked | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:4 G\nTypes:Creature Giant\nPT:5/5\n"},
};

QString readFile(const QString &path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
    return QString::fromUtf8(file.readAll());
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Counter Knight", "Test Counter Loxodon", "Knight-Errant of Eos"}) {
        deck.addCard(name, "main");
    }
    deck.addCard(QString::fromUtf8("Grishnákh, Brash Instigator"), "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Giant", "main");
    return deck.writeToString_Native().toStdString();
}

class ValueComparisonsTest : public ::testing::Test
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
        const QString forge = qEnvironmentVariable("FORGE_CARDSFOLDER");
        if (forge.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
        }
        server.library.addScript(QStringLiteral("knight_errant_of_eos"),
                                 readFile(forge + "/k/knight_errant_of_eos.txt"));
        server.library.addScript(QStringLiteral("grishnakh_brash_instigator"),
                                 readFile(forge + "/g/grishnakh_brash_instigator.txt"));
        server.library.addTokenScript(QStringLiteral("b_0_0_orc_army"),
                                      readFile(forge + "/../tokenscripts/b_0_0_orc_army.txt"));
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
        keepAllOpeningHands(game);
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
        player->getGame()->setActivePlayer(player->getPlayerId());
        player->getGame()->setActivePhase(3); // precombat main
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

    /// Through processGameCommand, as a client's command arrives, so the enter triggers are offered.
    static Response::ResponseCode
    resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges, bool mayRefuse = false)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        const auto code = caster->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!mayRefuse && code != Response::RespOk && event.HasExtension(Event_GameLogNotice::ext)) {
                ADD_FAILURE() << event.GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
        return code;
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

    static int handSize(const Server_Player *p)
    {
        return p->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Draws an arrow from @p from to a player (no target zone: the target is the player itself).
    static int drawPlayerArrow(Server_Player *caster, const Server_Card *from, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static Response::ResponseCode payCost(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
    }

    /// Activates ability 0 of @p source with pay_cost and returns the ability token on the stack (or null).
    static Server_Card *activate(Server_Player *player, const Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->isOfferedAbility()) {
                return c;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode answerAltPay(Server_Game *game, Server_Player *player, int cardId)
    {
        if (!game->getPendingResolve()) {
            return Response::RespContextError;
        }
        GameEventStorage ges;
        return player->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(cardId)}, ges);
    }
};

} // namespace

namespace
{

QStringList reasonsOfFace(const rules::CardScriptLibrary &library, const QString &name)
{
    const auto lookup = library.find(name);
    if (!lookup) {
        return {QStringLiteral("not-found")};
    }
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[0]);
    QStringList out = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        out += ability.reasons;
    }
    out.removeDuplicates();
    return out;
}

Server_Card *reflexiveOnStack(Server_Player *p)
{
    for (Server_Card *c : p->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            return c;
        }
    }
    return nullptr;
}

Server_Card *onTable(Server_Player *p, const QString &name)
{
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getName() == name) {
            return c;
        }
    }
    return nullptr;
}

void setPool(Server_Player *p, const QString &name, int value)
{
    for (Server_Counter *c : p->getCounters()) {
        if (c->getName() == name) {
            c->setCount(value);
            return;
        }
    }
    ADD_FAILURE() << "no counter " << name.toStdString();
}

/// Pays @p spell with @p white {W}, @p colorless {C} and the @p convokers.
Response::ResponseCode pay(Server_Player *p,
                           const Server_Card *spell,
                           int white,
                           int colorless,
                           const QList<Server_Card *> &convokers,
                           int red = 0)
{
    setPool(p, QStringLiteral("w"), white);
    setPool(p, QStringLiteral("x"), colorless);
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    setPool(p, QStringLiteral("r"), red);
    if (convokers.isEmpty()) { // an explicit payment is never asked whether to convoke
        auto *payment = cmd.mutable_payment();
        payment->set_w(white);
        payment->set_c(colorless);
    }
    for (const Server_Card *card : convokers) {
        auto *source = cmd.add_sources();
        source->set_card_id(card->getId());
        source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = p->cmdPayCost(cmd, rc, ges);
    if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
        if (code != Response::RespOk) {
            ADD_FAILURE() << re->DebugString();
        }
    }
    return code;
}

Response::ResponseCode undoMana(Server_Player *p)
{
    Command_UndoMana cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    return p->cmdUndoMana(cmd, rc, ges);
}

} // namespace

// Convoked$Amount: the server records how many creatures convoked the spell; the ETB trigger reads it off the
// permanent.
TEST_F(ValueComparisonsTest, ConvokedAmountIsTheNumberOfCreaturesThatConvoked)
{
    Server_Player *p0 = players[0];
    Server_Card *bearA = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bearB = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Test Counter Knight"), ZoneNames::HAND);
    ASSERT_TRUE(bearA && bearB && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 1, 2, {bearA, bearB}), Response::RespOk);
    EXPECT_EQ(spell->getConvoked(), 2);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *trigger = reflexiveOnStack(p0);
    ASSERT_NE(trigger, nullptr);
    const int before = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, trigger, ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), before + 2);
}

// Defined$ Convoked: each creature that convoked the spell gets a counter when the ETB trigger resolves; a creature
// that is no longer a creature by then is skipped.
TEST_F(ValueComparisonsTest, PutCounterOnConvokedCreatures)
{
    Server_Player *p0 = players[0];
    Server_Card *bearA = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bearB = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bearC = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Test Counter Loxodon"), ZoneNames::HAND);
    ASSERT_TRUE(bearA && bearB && bearC && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 1, 2, {bearA, bearB}), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *trigger = reflexiveOnStack(p0);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, trigger, ges2), Response::RespOk);
    const auto counters = [](Server_Card *c) { return c->getCounter(c->counterIdForType(QStringLiteral("P1P1"))); };
    EXPECT_EQ(counters(bearA), 1);
    EXPECT_EQ(counters(bearB), 1);
    EXPECT_EQ(counters(bearC), 0);
}

// Undoing the payment forgets the count; paying again records the new one (mana only: zero).
TEST_F(ValueComparisonsTest, UndoingThePaymentForgetsTheConvokeCount)
{
    Server_Player *p0 = players[0];
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Test Counter Knight"), ZoneNames::HAND);
    ASSERT_TRUE(bear && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 1, 3, {bear}), Response::RespOk);
    EXPECT_EQ(spell->getConvoked(), 1);
    ASSERT_EQ(undoMana(p0), Response::RespOk);
    EXPECT_EQ(spell->getConvoked(), -1);
    EXPECT_FALSE(bear->getTapped());
    ASSERT_EQ(pay(p0, spell, 1, 4, {}), Response::RespOk);
    EXPECT_EQ(spell->getConvoked(), 0);
}

// Knight-Errant of Eos: two creatures convoked, so the mana value 2 bears may be taken; one, so they may not.
TEST_F(ValueComparisonsTest, KnightErrantOfEosLooksForCreaturesUpToTheConvokeCount)
{
    ASSERT_EQ(reasonsOfFace(server.library, QStringLiteral("Knight-Errant of Eos")), QStringList());
    Server_Player *p0 = players[0];
    Server_Card *bearA = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bearB = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Knight-Errant of Eos"), ZoneNames::HAND);
    ASSERT_TRUE(bearA && bearB && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 1, 2, {bearA, bearB}), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *trigger = reflexiveOnStack(p0);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, trigger, ges2), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_GT(prompt->spec.options.size(), 0);
    for (const auto &option : prompt->spec.options) {
        EXPECT_EQ(option.label, QStringLiteral("Test Bear")); // mana value 2
    }
}

TEST_F(ValueComparisonsTest, KnightErrantOfEosTakesNothingAboveOneConvoker)
{
    Server_Player *p0 = players[0];
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Knight-Errant of Eos"), ZoneNames::HAND);
    ASSERT_TRUE(bear && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 1, 3, {bear}), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *trigger = reflexiveOnStack(p0);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, trigger, ges2), Response::RespOk);
    if (const PendingResolve *prompt = game->getPendingResolve()) {
        for (const auto &option : prompt->spec.options) {
            EXPECT_NE(option.label, QStringLiteral("Test Bear"));
        }
    }
}

// Grishnákh: "power less than or equal to the amassed Army's power" reads the carried Army.
TEST_F(ValueComparisonsTest, GrishnakhTakesOnlyACreatureNoStrongerThanTheArmy)
{
    ASSERT_EQ(reasonsOfFace(server.library, QString::fromUtf8("Grishnákh, Brash Instigator")), QStringList());
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *bear = moveFromDeck(p1, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *giant = moveFromDeck(p1, QStringLiteral("Test Giant"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QString::fromUtf8("Grishnákh, Brash Instigator"), ZoneNames::HAND);
    ASSERT_TRUE(bear && giant && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 0, 2, {}, 1), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *etb = reflexiveOnStack(p0);
    ASSERT_NE(etb, nullptr) << "stack " << p0->getZones().value(ZoneNames::STACK)->getCards().size() << " table "
                            << p0->getZones().value(ZoneNames::TABLE)->getCards().size();
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, etb, ges2), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);

    drawArrow(p0, reflex, p1, ZoneNames::TABLE, giant); // power 5, the Army has 2
    GameEventStorage ges3;
    EXPECT_NE(resolveCard(p0, reflex, ges3, true), Response::RespOk);
    EXPECT_NE(onTable(p1, QStringLiteral("Test Giant")), nullptr);
    EXPECT_EQ(onTable(p0, QStringLiteral("Test Giant")), nullptr);

    reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    clearArrows(p0);
    drawArrow(p0, reflex, p1, ZoneNames::TABLE, bear); // power 2
    GameEventStorage ges4;
    ASSERT_EQ(resolveCard(p0, reflex, ges4), Response::RespOk);
    EXPECT_NE(onTable(p0, QStringLiteral("Test Bear")), nullptr);

    // Undo the control change, then the enter trigger: the Army and the reflexive trigger go away as one unit.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_NE(onTable(p1, QStringLiteral("Test Bear")), nullptr);
    EXPECT_EQ(onTable(p0, QStringLiteral("Test Bear")), nullptr);
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(onTable(p0, QStringLiteral("Orc Army Token")), nullptr);
    Server_Card *again = reflexiveOnStack(p0);
    ASSERT_NE(again, nullptr) << "the enter trigger is back on the stack";
    GameEventStorage ges5;
    ASSERT_EQ(resolveCard(p0, again, ges5), Response::RespOk);
    EXPECT_NE(reflexiveOnStack(p0), nullptr);
}

// A reflexive trigger that carries Remembered reads TriggerRemembered$CardPower only when the parent chain really
// remembers cards. With nothing remembered, or only players, the set is empty and the power would read as 0.
namespace
{
QString reflexiveScript(const QString &name, const QString &parentLinks)
{
    return QStringLiteral("Name:%1\nManaCost:2 R\nTypes:Creature Goblin\nPT:1/1\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ TrigParent\n%2"
                          "SVar:TrigGainControl:DB$ GainControl | ValidTgts$ Creature.powerLEX+OppCtrl | "
                          "LoseControl$ EOT\n"
                          "SVar:X:TriggerRemembered$CardPower\n")
        .arg(name, parentLinks);
}
} // namespace

TEST_F(ValueComparisonsTest, ReflexiveTriggerWithNothingRememberedDoesNotReadCarriedPower)
{
    server.library.addScript(
        QStringLiteral("test_reflex_empty"),
        reflexiveScript(QStringLiteral("Test Reflex Empty"),
                        QStringLiteral("SVar:TrigParent:DB$ ImmediateTrigger | "
                                       "RememberObjects$ Remembered | Execute$ TrigGainControl\n")));
    EXPECT_TRUE(
        reasonsOfFace(server.library, QStringLiteral("Test Reflex Empty")).contains(QStringLiteral("valid:cmcLEX")));
}

TEST_F(ValueComparisonsTest, ReflexiveTriggerWithOnlyPlayersRememberedDoesNotReadCarriedPower)
{
    server.library.addScript(
        QStringLiteral("test_reflex_players"),
        reflexiveScript(QStringLiteral("Test Reflex Players"),
                        QStringLiteral("SVar:TrigParent:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                                       "RememberDiscardingPlayers$ True | SubAbility$ DBReflex\n"
                                       "SVar:DBReflex:DB$ ImmediateTrigger | RememberObjects$ Remembered | "
                                       "Execute$ TrigGainControl\n")));
    EXPECT_TRUE(
        reasonsOfFace(server.library, QStringLiteral("Test Reflex Players")).contains(QStringLiteral("valid:cmcLEX")));
}

// The amassed Army left the battlefield before the reflexive trigger resolved: its power is not known, so the
// comparison must stay manual rather than read the vanished Army as power 0 (which would refuse every creature).
TEST_F(ValueComparisonsTest, GrishnakhDoesNotReadAnArmyThatLeftAsPowerZero)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *bear = moveFromDeck(p1, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveFromDeck(p0, QString::fromUtf8("Grishnákh, Brash Instigator"), ZoneNames::HAND);
    ASSERT_TRUE(bear && card);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(pay(p0, spell, 0, 2, {}, 1), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *etb = reflexiveOnStack(p0);
    ASSERT_NE(etb, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, etb, ges2), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);

    // The Army dies in response.
    Server_Card *army = onTable(p0, QStringLiteral("Orc Army Token"));
    ASSERT_NE(army, nullptr);
    {
        CardToMove move;
        move.set_card_id(army->getId());
        GameEventStorage mges;
        ASSERT_EQ(p0->moveCard(mges, p0->getZones().value(ZoneNames::TABLE), {&move},
                               p0->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);

    drawArrow(p0, reflex, p1, ZoneNames::TABLE, bear); // power 2: refused as "not legal" only if the Army read as 0
    GameEventStorage ges3;
    EXPECT_NE(resolveCard(p0, reflex, ges3, true), Response::RespOk);
    bool askedForManual = false;
    for (const auto *item : ges3.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const QString reason = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            askedForManual = askedForManual || reason.contains(QStringLiteral("resolve it by hand"));
        }
    }
    EXPECT_TRUE(askedForManual) << "the lost Army's power must leave the comparison unknown, not zero";
    EXPECT_NE(onTable(p1, QStringLiteral("Test Bear")), nullptr);
    EXPECT_EQ(onTable(p0, QStringLiteral("Test Bear")), nullptr); // nothing moved; nothing to undo
}
