/** @file multi_land_tap_color_test.cpp
 *  @brief Tapping several lands that make different or any colours: each land is asked its own colour,
 *         the answer names the land (`Response_TapForMana.card_id`), each land adds the colour picked for
 *         it, undo reverses the taps one by one, and a payment tapping several lands uses one choice per
 *         source. Scripts are made-up cards in Forge syntax.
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
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Three dual lands with overlapping pairs, all on the same Combo-choose path.
    {"prairie",
     "Name:Test Prairie\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U | SpellDescription$ Add {W} or {U}.\n"},
    {"slough",
     "Name:Test Slough\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo U B | SpellDescription$ Add {U} or {B}.\n"},
    {"crag",
     "Name:Test Crag\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo B R | SpellDescription$ Add {B} or {R}.\n"},
    {"anyland", "Name:Test Anyland\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Any | SpellDescription$ Add one mana "
                "of any color.\n"},
    // Paying W U B with the three dual lands above.
    {"charm", "Name:Test Charm\nManaCost:W U B\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Prairie", "Test Slough", "Test Crag", "Test Anyland", "Test Charm"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

struct Tapped
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_TapForMana response;
    bool hasResponse = false;
};

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

class MultiLandTapColorTest : public ::testing::Test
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
        game->setActivePhase(3);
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

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = -1,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Sends Command_PayCost tapping @p sources (ability 0) with one choice letter per source.
    static Paid paySources(Server_Player *player,
                           const Server_Card *spell,
                           const QList<Server_Card *> &sources,
                           const QList<QString> &choices,
                           GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        for (int i = 0; i < sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(sources[i]->getId());
            source->set_ability_index(0);
            if (!choices.value(i).isEmpty()) {
                source->add_choice(choices.value(i).toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }
};

TEST_F(MultiLandTapColorTest, ThreeDualLandsAreEachAskedAndAddTheirOwnColour)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *prairie = put(p, "Test Prairie");
    Server_Card *slough = put(p, "Test Slough");
    Server_Card *crag = put(p, "Test Crag");
    ASSERT_TRUE(prairie && slough && crag);

    // Tapping the three lands together asks each one its own colour; none changes state yet.
    struct Ask
    {
        Server_Card *land;
        QStringList options;
    };
    const QList<Ask> asks = {{prairie, {"W", "U"}}, {slough, {"U", "B"}}, {crag, {"B", "R"}}};
    QList<int> abilityIndexes;
    for (const Ask &ask : asks) {
        GameEventStorage ges;
        const Tapped asked = tap(p, ask.land, ges);
        ASSERT_EQ(asked.code, Response::RespOk);
        ASSERT_TRUE(asked.hasResponse);
        EXPECT_TRUE(asked.response.needs_choice());
        EXPECT_EQ(asked.response.card_id(), ask.land->getId()) << "the answer names its own land";
        EXPECT_EQ(asked.response.amount(), 1);
        QStringList options;
        for (const std::string &opt : asked.response.options()) {
            options << QString::fromStdString(opt);
        }
        EXPECT_EQ(options, ask.options);
        abilityIndexes << asked.response.ability_index();
        EXPECT_FALSE(ask.land->getTapped());
        EXPECT_TRUE(ges.getGameEventList().isEmpty()) << "a question changes nothing";
    }
    for (const char *colour : {"w", "u", "b", "r", "g", "x"}) {
        EXPECT_EQ(pool(p, colour), 0) << colour;
    }

    // Answer each prompt with a different colour: W for the prairie, U for the slough, R for the crag.
    const QStringList picks = {"W", "U", "R"};
    for (int i = 0; i < asks.size(); ++i) {
        GameEventStorage ges;
        const Tapped done = tap(p, asks[i].land, ges, abilityIndexes[i], {picks[i]});
        ASSERT_EQ(done.code, Response::RespOk) << picks[i].toStdString();
        ASSERT_TRUE(done.hasResponse);
        EXPECT_FALSE(done.response.needs_choice());
        EXPECT_EQ(done.response.card_id(), asks[i].land->getId());
        EXPECT_TRUE(asks[i].land->getTapped());
        const auto added = noticesOf(ges, Event_GameLogNotice::MANA_ADDED);
        ASSERT_EQ(added.size(), 1);
        EXPECT_EQ(added.first().reason(), picks[i].toStdString());
    }
    EXPECT_EQ(pool(p, "w"), 1);
    EXPECT_EQ(pool(p, "u"), 1);
    EXPECT_EQ(pool(p, "r"), 1);
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_EQ(pool(p, "g"), 0);

    // Undo reverses the taps one by one in reverse order.
    const QStringList undoColours = {"r", "u", "w"};
    const QList<Server_Card *> reversed = {crag, slough, prairie};
    for (int i = 0; i < reversed.size(); ++i) {
        GameEventStorage undo;
        ASSERT_EQ(undoMana(p, undo), Response::RespOk) << i;
        EXPECT_FALSE(reversed[i]->getTapped());
        for (int j = 0; j <= i; ++j) {
            EXPECT_FALSE(reversed[j]->getTapped()) << "already undone";
        }
        for (int j = i + 1; j < reversed.size(); ++j) {
            EXPECT_TRUE(reversed[j]->getTapped()) << "not undone yet";
        }
        EXPECT_EQ(pool(p, undoColours[i]), 0) << undoColours[i].toStdString();
    }
    EXPECT_EQ(pool(p, "w") + pool(p, "u") + pool(p, "r"), 0);
    GameEventStorage extra;
    EXPECT_EQ(undoMana(p, extra), Response::RespContextError);
}

TEST_F(MultiLandTapColorTest, AnyColourLandPromptsAlongsideDualLandsAndTakesItsPick)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *any = put(p, "Test Anyland");
    Server_Card *prairie = put(p, "Test Prairie");
    Server_Card *forest = put(p, "Forest");
    ASSERT_TRUE(any && prairie && forest);

    GameEventStorage anyGes;
    const Tapped anyAsk = tap(p, any, anyGes);
    ASSERT_EQ(anyAsk.code, Response::RespOk);
    EXPECT_TRUE(anyAsk.response.needs_choice());
    EXPECT_EQ(anyAsk.response.card_id(), any->getId());
    QStringList anyOptions;
    for (const std::string &opt : anyAsk.response.options()) {
        anyOptions << QString::fromStdString(opt);
    }
    EXPECT_EQ(anyOptions, (QStringList{"W", "U", "B", "R", "G"}));

    // Single-colour land asks nothing and would not share a neighbour's pick.
    GameEventStorage forestGes;
    const Tapped forestTap = tap(p, forest, forestGes);
    ASSERT_EQ(forestTap.code, Response::RespOk);
    ASSERT_TRUE(forestTap.hasResponse);
    EXPECT_FALSE(forestTap.response.needs_choice());
    EXPECT_EQ(forestTap.response.card_id(), forest->getId());
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(pool(p, "g"), 1);

    GameEventStorage prairieGes;
    const Tapped prairieAsk = tap(p, prairie, prairieGes, -1, {"U"});
    ASSERT_EQ(prairieAsk.code, Response::RespOk);
    EXPECT_EQ(prairieAsk.response.card_id(), prairie->getId());
    EXPECT_TRUE(prairie->getTapped());
    EXPECT_EQ(pool(p, "u"), 1);

    GameEventStorage pickGes;
    const Tapped picked = tap(p, any, pickGes, anyAsk.response.ability_index(), {"B"});
    ASSERT_EQ(picked.code, Response::RespOk);
    EXPECT_TRUE(picked.response.card_id() == any->getId());
    EXPECT_TRUE(any->getTapped());
    EXPECT_EQ(pool(p, "b"), 1);
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(pool(p, "u"), 1);

    // Undo in reverse order: any, prairie, forest.
    EXPECT_EQ(undoMana(p, pickGes), Response::RespOk);
    EXPECT_FALSE(any->getTapped());
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_EQ(undoMana(p, prairieGes), Response::RespOk);
    EXPECT_FALSE(prairie->getTapped());
    EXPECT_EQ(pool(p, "u"), 0);
    EXPECT_EQ(undoMana(p, forestGes), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(MultiLandTapColorTest, RefusalNamesTheLandThatWasPickRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *prairie = put(p, "Test Prairie");
    Server_Card *slough = put(p, "Test Slough");
    ASSERT_TRUE(prairie && slough);

    GameEventStorage ges;
    const Tapped refused = tap(p, slough, ges, -1, {"W"});
    EXPECT_EQ(refused.code, Response::RespContextError);
    ASSERT_TRUE(refused.hasResponse);
    EXPECT_EQ(refused.response.card_id(), slough->getId());
    EXPECT_FALSE(slough->getTapped());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::MANA_REFUSED).size(), 1);

    // A wrong pick for one land changes nothing for its neighbours either.
    GameEventStorage okGes;
    const Tapped ok = tap(p, prairie, okGes, -1, {"W"});
    EXPECT_EQ(ok.code, Response::RespOk);
    EXPECT_EQ(ok.response.card_id(), prairie->getId());
    EXPECT_EQ(pool(p, "w"), 1);
}

TEST_F(MultiLandTapColorTest, PaymentUsesOneChoicePerSourceAndUndoesThemTogether)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *prairie = put(p, "Test Prairie");
    Server_Card *slough = put(p, "Test Slough");
    Server_Card *crag = put(p, "Test Crag");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    ASSERT_TRUE(prairie && slough && crag && charm);

    // A source with more than one colour and no pick is refused before anything is tapped.
    GameEventStorage missingGes;
    const Paid missing = paySources(p, charm, {prairie, slough, crag}, {"W", "", "B"}, missingGes);
    EXPECT_EQ(missing.code, Response::RespContextError);
    ASSERT_TRUE(missing.hasResponse);
    EXPECT_FALSE(missing.response.paid());
    EXPECT_FALSE(prairie->getTapped());
    EXPECT_FALSE(slough->getTapped());
    EXPECT_FALSE(crag->getTapped());
    bool namesSource = false;
    for (const std::string &issue : missing.response.issues()) {
        if (QString::fromStdString(issue).contains(QLatin1String("Test Slough")) &&
            QString::fromStdString(issue).contains(QLatin1String("choose the mana"))) {
            namesSource = true;
        }
    }
    EXPECT_TRUE(namesSource);

    // One choice per source: W from the prairie, U from the slough, B from the crag.
    GameEventStorage payGes;
    const Paid paid = paySources(p, charm, {prairie, slough, crag}, {"W", "U", "B"}, payGes);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.issues_size(), 0);
    EXPECT_TRUE(prairie->getTapped());
    EXPECT_TRUE(slough->getTapped());
    EXPECT_TRUE(crag->getTapped());
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_EQ(pool(p, "u"), 0);
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_EQ(pool(p, "r"), 0);
    EXPECT_EQ(noticesOf(payGes, Event_GameLogNotice::COST_PAID).size(), 1);

    // The payment and all three taps undo together.
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_FALSE(prairie->getTapped());
    EXPECT_FALSE(slough->getTapped());
    EXPECT_FALSE(crag->getTapped());
    EXPECT_EQ(noticesOf(undo, Event_GameLogNotice::MANA_UNDONE).size(), 1);
}

} // namespace
