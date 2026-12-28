/** @file t8_582_delve_and_improvise_a_count_pick_that_test.cpp
 *  @brief KW-DELVE / KW-IMPROVISE: a count pick that pays generic mana only (CR 702.65, 702.127).
 *         Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; the fixture assigns it in SetUp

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
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    // Delve: each card exiled from the graveyard pays {1} generic.
    {"cruise", "Name:Test Cruise\nManaCost:7 U\nTypes:Instant\nK:Delve\nA:SP$ Draw | NumCards$ 1\n"},
    // Improvise: each artifact tapped pays {1} generic; X is generic too.
    {"whir", "Name:Test Whir\nManaCost:X U U U\nTypes:Instant\nK:Improvise\nA:SP$ Draw | NumCards$ 1\n"},
    {"plainspell", "Name:Test Plain Spell\nManaCost:2\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"delvecantrip", "Name:Test Delve Cantrip\nManaCost:2\nTypes:Instant\nK:Delve\nA:SP$ Draw | NumCards$ 1\n"},
    {"rock", "Name:Test Rock\nManaCost:0\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"},
    {"filler", "Name:Test Filler\nManaCost:0\nTypes:Sorcery\n"},
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Improvise\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cruise", "Test Whir", "Test Plain Spell", "Test Delve Cantrip", "Test Rock",
                             "Test Bear", "Test Banner"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Filler", "main");
    }
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

struct Pay
{
    bool preview = false;
    int x = -1;         ///< -1: no X sent
    QList<int> sources; ///< card ids tapped for mana (ability 0)
    QList<int> picks;   ///< card ids sent as count picks (ability kConvokeAbilityIndex)
};

class DelveImproviseTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    static QList<Server_Card *> putMany(Server_Player *player, const QString &name, const char *to, int count)
    {
        QList<Server_Card *> result;
        for (int i = 0; i < count; ++i) {
            result.append(put(player, name, to));
        }
        return result;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static QString zoneName(const Server_Card *card)
    {
        return card && card->getZone() ? card->getZone()->getName() : QString();
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.x >= 0) {
            cmd.set_x(p.x);
        }
        for (const int id : p.sources) {
            auto *source = cmd.add_sources();
            source->set_card_id(id);
        }
        for (const int id : p.picks) {
            auto *source = cmd.add_sources();
            source->set_card_id(id);
            source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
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

    /// Answers the open prompt with the options whose card ids are @p ids.
    void answerWith(Server_Player *player, const QList<int> &ids)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (ids.contains(prompt->spec.options[i].cardId)) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

static QList<int> idsOf(const QList<Server_Card *> &cards)
{
    QList<int> ids;
    for (const Server_Card *card : cards) {
        ids << card->getId();
    }
    return ids;
}

TEST_F(DelveImproviseTest, DelveExilesCardsToPayGenericAndUndoReturnsThem)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Cruise", ZoneNames::STACK);
    const QList<Server_Card *> grave = putMany(p, "Test Filler", ZoneNames::GRAVE, 7);
    Server_Card *island = put(p, "Island");
    ASSERT_TRUE(spell && island);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.sources = {island->getId()}, .picks = idsOf(grave)});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_TRUE(island->getTapped());
    for (const Server_Card *card : grave) {
        EXPECT_EQ(zoneName(card), ZoneNames::EXILE);
    }
    // Delve adds no mana to the pool: the island's {U} paid the coloured pip and nothing is left.
    for (const char *name : {"w", "u", "b", "r", "g"}) {
        EXPECT_EQ(pool(p, name), 0) << name;
    }
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    for (const Server_Card *card : grave) {
        EXPECT_EQ(zoneName(card), ZoneNames::GRAVE);
    }
    EXPECT_FALSE(island->getTapped());
}

TEST_F(DelveImproviseTest, DelvePaysOnlyGenericNeverAColouredPip)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Cruise", ZoneNames::STACK);
    const QList<Server_Card *> grave = putMany(p, "Test Filler", ZoneNames::GRAVE, 8);
    ASSERT_TRUE(spell);
    GameEventStorage ges;
    // {7}{U}: eight cards would pay {8}, but only {7} is generic: refused, nothing exiled.
    const Paid over = pay(p, spell, ges, Pay{.picks = idsOf(grave)});
    EXPECT_EQ(over.code, Response::RespContextError);
    EXPECT_FALSE(over.response.paid());
    for (const Server_Card *card : grave) {
        EXPECT_EQ(zoneName(card), ZoneNames::GRAVE);
    }
    // One card pays one generic; the {U} is still short, so the payment is not made.
    const Paid short1 = pay(p, spell, ges, Pay{.picks = {grave.first()->getId()}});
    EXPECT_FALSE(short1.response.paid());
    EXPECT_EQ(zoneName(grave.first()), ZoneNames::GRAVE);
}

TEST_F(DelveImproviseTest, DelveAsksWhichCardsToExileAndPaysWithTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Delve Cantrip", ZoneNames::STACK);
    const QList<Server_Card *> grave = putMany(p, "Test Filler", ZoneNames::GRAVE, 2);
    ASSERT_TRUE(spell);
    GameEventStorage ges;
    // Nothing in the pool: two graveyard cards cover the {2}, so the payer is asked.
    const Paid asked = pay(p, spell, ges);
    EXPECT_FALSE(asked.response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr) << asked.response.DebugString();
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0);
    answerWith(p, idsOf(grave));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (const Server_Card *card : grave) {
        EXPECT_EQ(zoneName(card), ZoneNames::EXILE);
    }
}

TEST_F(DelveImproviseTest, ImproviseTapsArtifactsForGenericOnly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Whir", ZoneNames::STACK);
    const QList<Server_Card *> rocks = putMany(p, "Test Rock", ZoneNames::TABLE, 2);
    Server_Card *island1 = put(p, "Island");
    Server_Card *island2 = put(p, "Island");
    Server_Card *island3 = put(p, "Island");
    ASSERT_TRUE(spell && island1 && island2 && island3);
    GameEventStorage ges;
    // X = 2: {2}{U}{U}{U}; two artifacts pay the {2}, three islands the pips.
    const Paid paid =
        pay(p, spell, ges,
            Pay{.x = 2, .sources = {island1->getId(), island2->getId(), island3->getId()}, .picks = idsOf(rocks)});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    for (const Server_Card *rock : rocks) {
        EXPECT_TRUE(rock->getTapped());
    }
    for (const char *name : {"w", "u", "b", "r", "g"}) {
        EXPECT_EQ(pool(p, name), 0) << name;
    }
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    for (const Server_Card *rock : rocks) {
        EXPECT_FALSE(rock->getTapped());
    }
}

TEST_F(DelveImproviseTest, ImproviseNeverPaysAColouredOrColourlessPip)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Whir", ZoneNames::STACK);
    const QList<Server_Card *> rocks = putMany(p, "Test Rock", ZoneNames::TABLE, 3);
    ASSERT_TRUE(spell);
    GameEventStorage ges;
    // X = 0: {U}{U}{U}, no generic at all: three artifacts would pay {3} but there is nothing to pay.
    const Paid paid = pay(p, spell, ges, Pay{.x = 0, .picks = idsOf(rocks)});
    EXPECT_EQ(paid.code, Response::RespContextError);
    for (const Server_Card *rock : rocks) {
        EXPECT_FALSE(rock->getTapped());
    }
}

TEST_F(DelveImproviseTest, OnlyYourUntappedArtifactsImprovise)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Whir", ZoneNames::STACK);
    Server_Card *rock = put(p, "Test Rock");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *foeRock = put(players[1], "Test Rock");
    ASSERT_TRUE(spell && rock && bear && foeRock);
    rock->setTapped(true);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, spell, ges, Pay{.x = 1, .picks = {rock->getId()}}).code, Response::RespContextError);
    EXPECT_EQ(pay(p, spell, ges, Pay{.x = 1, .picks = {bear->getId()}}).code, Response::RespContextError);
    EXPECT_EQ(pay(p, spell, ges, Pay{.x = 1, .picks = {foeRock->getId()}}).code, Response::RespContextError);
    EXPECT_FALSE(foeRock->getTapped());
}

TEST_F(DelveImproviseTest, GrantedImproviseTapsArtifacts)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Banner");
    Server_Card *spell = put(p, "Test Plain Spell", ZoneNames::STACK);
    const QList<Server_Card *> rocks = putMany(p, "Test Rock", ZoneNames::TABLE, 2);
    ASSERT_TRUE(spell);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.picks = idsOf(rocks)});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    for (const Server_Card *rock : rocks) {
        EXPECT_TRUE(rock->getTapped());
    }
}

TEST_F(DelveImproviseTest, ASpellWithoutTheKeywordCannotPick)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Plain Spell", ZoneNames::STACK);
    Server_Card *rock = put(p, "Test Rock");
    Server_Card *filler = put(p, "Test Filler", ZoneNames::GRAVE);
    ASSERT_TRUE(spell && rock && filler);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, spell, ges, Pay{.picks = {rock->getId()}}).code, Response::RespContextError);
    EXPECT_EQ(pay(p, spell, ges, Pay{.picks = {filler->getId()}}).code, Response::RespContextError);
    EXPECT_FALSE(rock->getTapped());
}

TEST_F(DelveImproviseTest, AutomationOffLeavesThePicksManual)
{
    startGame(false);
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Whir", ZoneNames::STACK);
    Server_Card *rock = put(p, "Test Rock");
    ASSERT_TRUE(spell && rock);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.x = 1, .picks = {rock->getId()}});
    EXPECT_FALSE(rock->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
