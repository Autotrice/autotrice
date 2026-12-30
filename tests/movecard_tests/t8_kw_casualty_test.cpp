/** @file t8_kw_casualty_test.cpp
 *  @brief Casualty N: the optional sacrifice of a creature with power N or greater is asked as the spell is cast and
 *         charged with it; when paid, a SpellCast trigger copies the spell. Made-up scripts only.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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

// Made-up cards, shaped like Rowan's Grim Search.
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"mouse", "Name:Test Mouse\nManaCost:G\nTypes:Creature Mouse\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cas", "Name:Test Casualty Gain\nManaCost:B\nTypes:Sorcery\nK:Casualty:2\n"
            "A:SP$ GainLife | LifeAmount$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Casualty Gain", "Test Mouse"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Swamp", "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The server's reply to Command_PayCost, as the client reads it.
struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasReason(const char *codeName) const
    {
        for (const std::string &reason : response.reasons()) {
            if (reason == codeName) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

class T8KwCasualtyTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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
        game->setActivePhase(3); // first main phase: a sorcery-speed cast is allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Casts @p name from hand: moves it onto the stack and opens its cast choices.
    Server_Card *castFromHand(Server_Player *player, const QString &name, GameEventStorage &ges)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            inHand = put(player, name, ZoneNames::HAND);
        }
        EXPECT_NE(inHand, nullptr);
        if (!inHand) {
            return nullptr;
        }
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> before = stack->getCards();
        CardToMove move;
        move.set_card_id(inHand->getId());
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, stack, stack->getCards().size(), 0),
                  Response::RespOk);
        game->openCastChoices(ges);
        for (Server_Card *card : stack->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        ADD_FAILURE() << "cast card not on stack";
        return nullptr;
    }

    static Response::ResponseCode
    answer(Server_Player *player, uint32_t promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode cancelPrompt(Server_Player *player, uint32_t promptId, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.set_cancel(true);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the open prompt with @p options.
    Response::ResponseCode answerOpen(Server_Player *player, const QList<unsigned> &options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        GameEventStorage ges;
        return answer(player, pending->promptId, options, ges);
    }

    /// The index of the open prompt's option that is card @p cardId (-1 when none is).
    int optionOfCard(int cardId) const
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return -1;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                return i;
            }
        }
        return -1;
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        ResponseContainer rc(0);
        Paid out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static void arrowToCard(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                return counter->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, int w, int u, int b, int r, int g)
    {
        const QMap<QString, int> values{{"w", w}, {"u", u}, {"b", b}, {"r", r}, {"g", g}};
        for (Server_Counter *counter : player->getCounters()) {
            if (values.contains(counter->getName())) {
                counter->setCount(values.value(counter->getName()));
            }
        }
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

// The parser: Casualty N is an optional sacrifice of a creature with power N or greater, or "Don't pay".
TEST(T8KwCasualtyChoice, ParsesTheOptionalSacrificeAndTheCopyTrigger)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nK:Casualty:2\n"));
    const rules::ExtraCostChoice choice = rules::ExtraCostChoice::forFace(script.faces[0]);
    EXPECT_TRUE(choice.isSupported()) << "REASONS[" << choice.reasons.join(QLatin1Char(' ')).toStdString() << "]";
    EXPECT_TRUE(choice.optional);
    ASSERT_EQ(choice.options.size(), 2);
    EXPECT_NE(choice.options[0].part(QStringLiteral("Sac")), nullptr);
    EXPECT_TRUE(choice.options[1].parts.isEmpty());
    EXPECT_TRUE(script.faces[0].svars.contains(QStringLiteral("CasualtyCopy")));
    EXPECT_FALSE(script.faces[0].triggers.isEmpty());
    const rules::CardScript bad =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nK:Casualty:two\n"));
    EXPECT_FALSE(rules::ExtraCostChoice::forFace(bad.faces[0]).isSupported());
    EXPECT_FALSE(bad.faces[0].svars.contains(QStringLiteral("CasualtyCopy"))) << "no copy trigger for a bad shape";
    const rules::CardScript variable = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:B\nTypes:Creature\nK:Casualty:X:Sac<1/Creature>\n"));
    EXPECT_FALSE(variable.faces[0].svars.contains(QStringLiteral("CasualtyCopy")));
    EXPECT_TRUE(variable.faces[0].triggers.isEmpty());
}

// Undoing the payment gives the sacrificed creature back and takes the copy with it.
TEST_F(T8KwCasualtyTest, UndoingThePaymentClearsTheSacrificeRecord)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    const int bearId = bear->getId();
    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Casualty Gain", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    pay(p, spell, payGes);
    const int index = optionOfCard(bearId);
    ASSERT_GE(index, 0);
    ASSERT_EQ(answerOpen(p, {unsigned(index)}), Response::RespOk);
    ASSERT_EQ(spell->getBargained(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bearId), nullptr) << "the creature is back";
    EXPECT_EQ(spell->getBargained(), -1) << "a sacrifice by hand is still possible";
}

// #4014: paid by hand after answering "sacrifice". The trigger can't tell, so it refuses instead of making no copy.
TEST_F(T8KwCasualtyTest, ASacrificeByHandIsNotTakenForDeclined)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear", ZoneNames::TABLE), nullptr);
    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Casualty Gain", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    game->offerTriggers(ansGes);
    const QList<Server_Card *> mine = offers(p);
    ASSERT_EQ(mine.size(), 1);
    GameEventStorage trigGes;
    resolve(p, mine[0], trigGes);
    EXPECT_FALSE(refusalOf(trigGes).isEmpty()) << "copy by hand";
}

// A refused payment (no creature with enough power) records no sacrifice.
TEST_F(T8KwCasualtyTest, ARefusedPaymentRecordsNoSacrifice)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Mouse", ZoneNames::TABLE), nullptr);
    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Casualty Gain", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    pay(p, spell, payGes);
    EXPECT_EQ(spell->getBargained(), -1);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the question is asked again";
    EXPECT_EQ(game->getPendingResolve()->castChoice, PendingResolve::CastExtraCost);
    ASSERT_EQ(answerOpen(p, {1}), Response::RespOk);
    EXPECT_EQ(spell->getBargained(), 0);
}

// Paying the sacrifice records it, and the spell is copied (two gains of 3).
TEST_F(T8KwCasualtyTest, SacrificeAFatEnoughCreatureAndTheSpellIsCopied)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    Server_Card *mouse = put(p, "Test Mouse", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(mouse, nullptr);
    const int bearId = bear->getId();
    const int mouseId = mouse->getId();

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Casualty Gain", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(QString::fromStdString(ask.prompt().options(1).label()), "Don't pay");
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getBargained(), -1) << "nothing is sacrificed yet";

    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    const Paid notYet = pay(p, spell, payGes);
    ASSERT_TRUE(notYet.hasResponse);
    EXPECT_FALSE(notYet.response.paid());
    EXPECT_EQ(optionOfCard(mouseId), -1) << "power 1 is too small to sacrifice";
    EXPECT_EQ(spell->getBargained(), -1);
    const int index = optionOfCard(bearId);
    ASSERT_GE(index, 0) << "the power-2 creature is offered";
    ASSERT_EQ(answerOpen(p, {unsigned(index)}), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(bearId), nullptr);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(mouseId), nullptr);
    EXPECT_EQ(spell->getBargained(), 1) << "the sacrifice is paid";

    const QList<Server_Card *> mine = offers(p);
    ASSERT_EQ(mine.size(), 1) << "the casualty copy trigger is offered";
    GameEventStorage trigGes;
    ASSERT_EQ(resolve(p, mine[0], trigGes), Response::RespOk) << refusalOf(trigGes).toStdString();
    EXPECT_EQ(copiesOn(p).size(), 1) << "one copy of the spell";
}

// Declining: nothing is sacrificed and no copy is made.
TEST_F(T8KwCasualtyTest, DecliningSacrificesNothingAndMakesNoCopy)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Casualty Gain", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {1}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getBargained(), 0);
    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    for (Server_Card *offer : offers(p)) {
        GameEventStorage trigGes;
        resolve(p, offer, trigGes);
    }
    EXPECT_TRUE(copiesOn(p).isEmpty()) << "no sacrifice, no copy";
}

} // namespace
