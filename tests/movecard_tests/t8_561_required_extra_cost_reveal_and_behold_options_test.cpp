/** @file t8_561_required_extra_cost_reveal_and_behold_options_test.cpp
 *  @brief T8-561 (block 17c): `Reveal<...>` and `Behold<...>` are picks of a required extra cost the server can
 *         read. The payer picks matching cards; nothing moves, a card shown from hand is revealed to the table, and
 *         the mana cost is still charged and undone as one unit.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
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
#include <libcockatrice/rules/cost.h>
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

// Made-up cards shaped like the ones the design note names: an Elemental spell with a required Reveal, and a spell
// with a required Behold (a hand card or a permanent).
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"elemental", "Name:Test Elemental\nManaCost:1 R\nTypes:Creature Elemental\nPT:2/2\n"},
    {"dragon", "Name:Test Dragon\nManaCost:2 R R\nTypes:Creature Dragon\nPT:4/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"flamekin", "Name:Test Flamekin Bladewhirl\nManaCost:R\nTypes:Creature Elemental Warrior\nPT:2/1\n"
                 "K:AlternateAdditionalCost:Reveal<1/Elemental>:3\n"
                 "A:SP$ Draw | NumCards$ 1\n"},
    {"exhale", "Name:Test Caustic Exhale\nManaCost:B\nTypes:Sorcery\n"
               "K:AlternateAdditionalCost:Behold<1/Dragon>:1 B\n"
               "A:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Flamekin Bladewhirl", "Test Caustic Exhale", "Test Elemental", "Test Dragon", "Test Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The server's reply to Command_PayCost, as the client reads it.
struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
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

/// The ids of every card revealed to the table in @p ges.
QList<int> revealedIds(const GameEventStorage &ges)
{
    QList<int> ids;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_RevealCards::ext)) {
            continue;
        }
        const Event_RevealCards &reveal = event.GetExtension(Event_RevealCards::ext);
        for (int i = 0; i < reveal.card_id_size(); ++i) {
            ids.append(reveal.card_id(i));
        }
    }
    return ids;
}

class T8561RequiredExtraCostRevealAndBeholdOptionsTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p to and returns it (never touches the hand).
    static Server_Card *putFromDeck(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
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

    /// Answers the open prompt with @p options.
    Response::ResponseCode answerOpen(Server_Player *player, const QList<unsigned> &options, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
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
};

// Reveal: the pick lists matching cards in hand only (not another hand card, not a permanent of the type), the
// chosen card is revealed and stays in hand, and the mana cost is charged and undone as one unit.
TEST_F(T8561RequiredExtraCostRevealAndBeholdOptionsTest, RevealListsHandCardsOnlyAndSpendsOnlyMana)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *elemental = put(p, "Test Elemental", ZoneNames::HAND);
    ASSERT_NE(elemental, nullptr);
    ASSERT_NE(put(p, "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(putFromDeck(p, "Test Elemental", ZoneNames::TABLE), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Flamekin Bladewhirl", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(0).label()).contains("Reveal"));
    EXPECT_EQ(QString::fromStdString(ask.prompt().options(1).label()), "Pay {3}");
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 0, 0, 1, 0);
    GameEventStorage payGes;
    const Paid asked = pay(p, spell, payGes);
    ASSERT_TRUE(asked.hasResponse);
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *pick = game->getPendingResolve();
    ASSERT_NE(pick, nullptr) << asked.response.DebugString();
    ASSERT_EQ(pick->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(pick->spec.options.size(), 1) << "one Elemental in hand; the Bear and the permanent are not options";
    EXPECT_EQ(pick->spec.options[0].cardId, elemental->getId());
    EXPECT_EQ(pick->spec.options[0].zoneName, QString(ZoneNames::HAND));

    GameEventStorage pickGes;
    ASSERT_EQ(answerOpen(p, {0}, pickGes), Response::RespOk);
    EXPECT_EQ(pool(p, "r"), 0);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(elemental->getId()), nullptr) << "a reveal moves nothing";
    EXPECT_TRUE(revealedIds(pickGes).contains(elemental->getId())) << "the chosen card is shown to the table";

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(pool(p, "r"), 1);

    // Pay again and finish the cast: the effect resolves.
    GameEventStorage payAgainGes;
    ASSERT_FALSE(pay(p, spell, payAgainGes).response.paid());
    const int again = optionOfCard(elemental->getId());
    ASSERT_GE(again, 0);
    GameEventStorage pickAgainGes;
    ASSERT_EQ(answerOpen(p, {unsigned(again)}, pickAgainGes), Response::RespOk);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + 1) << "Draw 1";
}

// Behold: a matching permanent you control is accepted, stays on the battlefield, and nothing is revealed.
TEST_F(T8561RequiredExtraCostRevealAndBeholdOptionsTest, BeholdAcceptsADragonYouControl)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *permanent = put(p, "Test Dragon", ZoneNames::TABLE);
    ASSERT_NE(permanent, nullptr);
    Server_Card *inHand = put(p, "Test Dragon", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    ASSERT_NE(put(p, "Test Bear", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Caustic Exhale", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(0).label()).contains("Behold"));
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    const Paid asked = pay(p, spell, payGes);
    ASSERT_TRUE(asked.hasResponse);
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *pick = game->getPendingResolve();
    ASSERT_NE(pick, nullptr);
    ASSERT_EQ(pick->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(pick->spec.options.size(), 2) << "the hand Dragon and the permanent Dragon; not the Bear";
    const int fromTable = optionOfCard(permanent->getId());
    ASSERT_GE(fromTable, 0);
    EXPECT_EQ(pick->spec.options[fromTable].zoneName, QString(ZoneNames::TABLE));
    const int fromHand = optionOfCard(inHand->getId());
    ASSERT_GE(fromHand, 0);
    EXPECT_EQ(pick->spec.options[fromHand].zoneName, QString(ZoneNames::HAND));

    GameEventStorage pickGes;
    ASSERT_EQ(answerOpen(p, {unsigned(fromTable)}, pickGes), Response::RespOk);
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(permanent->getId()), nullptr) << "beholding moves nothing";
    EXPECT_FALSE(revealedIds(pickGes).contains(permanent->getId()))
        << "a permanent is already public: nothing is revealed";

    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk);
}

// Behold a card from hand: it is revealed to the table and stays in hand.
TEST_F(T8561RequiredExtraCostRevealAndBeholdOptionsTest, BeholdFromHandRevealsAndKeepsTheCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *inHand = put(p, "Test Dragon", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Caustic Exhale", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    ASSERT_FALSE(pay(p, spell, payGes).response.paid());
    const int index = optionOfCard(inHand->getId());
    ASSERT_GE(index, 0);
    GameEventStorage pickGes;
    ASSERT_EQ(answerOpen(p, {unsigned(index)}, pickGes), Response::RespOk);
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(inHand->getId()), nullptr);
    EXPECT_TRUE(revealedIds(pickGes).contains(inHand->getId()));
}

// The parser reads both parts as picks, so the extra-cost choice is one the server can pay.
TEST(T8561ExtraCostChoice, ReadsRevealAndBeholdAsPicks)
{
    const auto faceOf = [](const char *keyword) {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nK:%1\n").arg(QString::fromLatin1(keyword));
        return rules::CardScript::parse(text).faces[0];
    };
    const rules::ExtraCostChoice reveal =
        rules::ExtraCostChoice::forFace(faceOf("AlternateAdditionalCost:Reveal<1/Elf>:3"));
    EXPECT_TRUE(reveal.isSupported());
    ASSERT_EQ(reveal.options.size(), 2);

    const rules::ExtraCostChoice behold =
        rules::ExtraCostChoice::forFace(faceOf("AlternateAdditionalCost:Behold<1/Dragon>:1 B"));
    EXPECT_TRUE(behold.isSupported());
    ASSERT_EQ(behold.options.size(), 2);

    const auto pickOf = [](const char *costText) {
        const rules::Cost cost = rules::Cost::parse(QString::fromLatin1(costText));
        EXPECT_EQ(cost.parts.size(), 1);
        rules::AltCostPick pick;
        QStringList why;
        EXPECT_TRUE(cost.parts.isEmpty() || rules::AltCostPick::fromAbilityCostPart(cost.parts[0], pick, why));
        return pick;
    };
    EXPECT_EQ(pickOf("Reveal<1/Elf>").kind, rules::AltCostPick::Reveal);
    EXPECT_EQ(pickOf("Behold<1/Dragon>").kind, rules::AltCostPick::Behold);
}

} // namespace
