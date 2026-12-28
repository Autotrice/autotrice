/** @file token_created_expend_test.cpp
 *  @brief W20-14 part 2: TokenCreated, TokenCreatedOnce, and ManaExpend triggers.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/undo_entries.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const char *kTokenScripts[][2] = {
    {"w_1_1_spirit", "Name:Spirit Token\nManaCost:no cost\nTypes:Creature Spirit\nColors:white\nPT:1/1\n"},
    {"c_a_treasure", "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n"},
    // The real token script (cockatrice-commander#1199), under its own key so the triggers above keep theirs.
    {"c_a_treasure_sac", "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n"
                         "A:AB$ Mana | Cost$ T Sac<1/CARDNAME/this token> | Produced$ Any | Amount$ 1 | "
                         "SpellDescription$ Add one mana of any color.\n"},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"make_three_spirits", "Name:Test Three Spirits\nManaCost:2 W\nTypes:Sorcery\n"
                           "A:SP$ Token | TokenAmount$ 3 | TokenScript$ w_1_1_spirit | TokenOwner$ You\n"},
    {"make_two_batches",
     "Name:Test Two Batches\nManaCost:2 W\nTypes:Sorcery\n"
     "A:SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_spirit | TokenOwner$ You | SubAbility$ DBMore\n"
     "SVar:DBMore:DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_spirit | TokenOwner$ You\n"},
    {"make_real_treasure", "Name:Test Make Real Treasure\nManaCost:1 R\nTypes:Sorcery\n"
                           "A:SP$ Token | TokenAmount$ 1 | TokenScript$ c_a_treasure_sac | TokenOwner$ You\n"},
    {"make_treasure", "Name:Test Make Treasure\nManaCost:1 R\nTypes:Sorcery\n"
                      "A:SP$ Token | TokenAmount$ 1 | TokenScript$ c_a_treasure | TokenOwner$ You\n"},
    {"token_watcher", "Name:Test Token Drain\nManaCost:3 B\nTypes:Creature Bat\nPT:2/3\n"
                      "T:Mode$ TokenCreated | ValidPlayer$ You | ValidToken$ Card.token+YouCtrl | "
                      "TriggerZones$ Battlefield | Execute$ TrigDrain\n"
                      "SVar:TrigDrain:DB$ LoseLife | LifeAmount$ 1 | Defined$ Opponent\n"},
    {"etb_watcher", "Name:Test ETB Watcher\nManaCost:1 W\nTypes:Creature Cat\nPT:1/1\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                    "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                    "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"story_watcher",
     "Name:Test Story Watcher\nManaCost:1 W\nTypes:Artifact\n"
     "T:Mode$ TokenCreatedOnce | ValidToken$ Creature.YouOwn | TriggerZones$ Battlefield | Execute$ TrigStory\n"
     "SVar:TrigStory:DB$ PutCounter | Defined$ Self | CounterType$ STORY | CounterNum$ 1\n"},
    {"first_token_watcher",
     "Name:Test First Token\nManaCost:2 U R W\nTypes:Creature Bird\nPT:3/4\n"
     "T:Mode$ TokenCreatedOnce | OnlyFirst$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2\n"},
    {"gated_treasure_watcher",
     "Name:Test Gated Treasure\nManaCost:1 B\nTypes:Creature Vampire\nPT:2/1\n"
     "T:Mode$ TokenCreated | ValidPlayer$ You | ValidToken$ Treasure | "
     "IsPresent$ Treasure.token+YouCtrl | PresentCompare$ GE2 | TriggerZones$ Battlefield | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"expend_four", "Name:Test Expend Four\nManaCost:1 G\nTypes:Creature Raccoon\nPT:2/2\n"
                    "T:Mode$ ManaExpend | Amount$ 4 | Player$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                    "SVar:TrigGain:DB$ GainLife | LifeAmount$ 3\n"},
    {"expend_six", "Name:Test Expend Six\nManaCost:3 R\nTypes:Creature Bird\nPT:4/4\n"
                   "T:Mode$ ManaExpend | Amount$ 6 | Player$ You | TriggerZones$ Battlefield | Execute$ TrigHurt\n"
                   "SVar:TrigHurt:DB$ LoseLife | LifeAmount$ 2 | Defined$ Opponent\n"},
    {"cost_two_spell", "Name:Test Two Spell\nManaCost:1 R\nTypes:Sorcery\n"
                       "A:SP$ GainLife | LifeAmount$ 1\n"},
    {"cost_six_spell", "Name:Test Six Spell\nManaCost:4 R R\nTypes:Sorcery\n"
                       "A:SP$ GainLife | LifeAmount$ 1\n"},
    {"convoke_four_spell", "Name:Test Convoke Four\nManaCost:3 R\nTypes:Sorcery\nK:Convoke\n"
                           "A:SP$ GainLife | LifeAmount$ 1\n"},
    {"cost_four_ability", "Name:Test Mana Sink\nManaCost:1\nTypes:Artifact\n"
                          "A:AB$ GainLife | Cost$ 4 | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const auto &[path, text] : kScripts) {
        Q_UNUSED(path);
        const QString firstLine = QString::fromLatin1(text).section(QLatin1Char('\n'), 0, 0);
        const QString cardName = firstLine.mid(5);
        for (int i = 0; i < 6; ++i) {
            deck.addCard(cardName, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TokenCreatedExpendTest : public ::testing::Test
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
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
        }
        for (const auto &[path, text] : kScripts) {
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode paySpell(Server_Player *player,
                                           Server_Card *spell,
                                           GameEventStorage &ges,
                                           const QList<int> &convokeIds = {})
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell ? spell->getId() : 0);
        for (const int id : convokeIds) {
            auto *source = cmd->add_sources();
            source->set_card_id(id);
            source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
        }
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        if (code == Response::RespOk) {
            if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
                EXPECT_TRUE(re->paid()) << "expected payment to complete";
            }
        }
        return code;
    }

    static Response::ResponseCode setPhase(Server_Player *player, int phase)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static void addMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        const Server_Counter *c = player->getCounters().value(id, nullptr);
        ASSERT_NE(c, nullptr) << "no mana counter " << letter.toLatin1();
        Command_SetCounter cmd;
        cmd.set_counter_id(id);
        cmd.set_value(c->getCount() + amount);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }

    static QList<Server_Card *> offersOnStack(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
            if (c->isOfferedTrigger() && !c->isOfferedAbility()) {
                out.append(c);
            }
        }
        return out;
    }

    static int lifeOf(Server_Player *player)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c && c->getName() == QLatin1String("life")) {
                return c->getCount();
            }
        }
        return -1;
    }

    /// A client's Command_CreateToken of @p count tokens named @p name at (0, 0); the count is left unset when empty.
    static Response::ResponseCode
    createTokens(Server_Player *player, const QString &name, std::optional<int> count, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_name(name.toStdString());
        cmd->set_types("Creature");
        cmd->set_destroy_on_zone_change(true);
        if (count) {
            cmd->set_count(*count);
        }
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    /// The tokens on @p player's battlefield.
    static QList<Server_Card *> tokensOn(Server_Player *player)
    {
        QList<Server_Card *> tokens;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getDestroyOnZoneChange()) {
                tokens.append(card);
            }
        }
        return tokens;
    }

    /// How many trigger offers wait on @p player's stack, counting each merged offer's members.
    static int offeredCount(Server_Player *player)
    {
        int count = 0;
        for (const Server_Card *offer : offersOnStack(player)) {
            count += offer->getOfferCount();
        }
        return count;
    }
};

TEST_F(TokenCreatedExpendTest, TokenCreatedFiresPerTokenAndUndoesCleanly)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    ASSERT_NE(put(p0, "Test Token Drain"), nullptr);
    Server_Card *spell = put(p0, "Test Three Spirits", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolve(p0, spell, ges), Response::RespOk);
    const QList<Server_Card *> offers = offersOnStack(p0);
    // G1a: the three identical triggers share one token; each resolve takes one member.
    ASSERT_EQ(offers.size(), 1);
    ASSERT_EQ(offers.first()->getOfferCount(), 3) << "TokenCreated triggers once per created token";

    for (int i = 0; i < 3; ++i) {
        GameEventStorage trigGes;
        ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), trigGes), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(p1), 37);

    // Undo the 3 trigger resolves, then undo the token-creating spell.
    for (int i = 0; i < 3; ++i) {
        GameEventStorage undoTrig;
        ASSERT_EQ(undoResolve(p0, undoTrig), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(p1), 40);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    EXPECT_EQ(offersOnStack(p0).first()->getOfferCount(), 3);

    GameEventStorage undoSpell;
    ASSERT_EQ(undoResolve(p0, undoSpell), Response::RespOk);
    EXPECT_EQ(offersOnStack(p0).size(), 0);
    EXPECT_EQ(zone(p0, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(TokenCreatedExpendTest, TokenCreatedRespectsInterveningIfAndOpponentIsolation)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    ASSERT_NE(put(p0, "Test Token Drain"), nullptr);
    ASSERT_NE(put(p0, "Test Gated Treasure"), nullptr);

    // Opponent creating a token does not trigger p0's ValidPlayer$ You / Card.token+YouCtrl watchers.
    Server_Card *oppSpell = put(p1, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(oppSpell, nullptr);
    GameEventStorage oppGes;
    ASSERT_EQ(resolve(p1, oppSpell, oppGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // First Treasure for p0: Token Drain triggers, Gated Treasure (GE2) does not.
    Server_Card *t1 = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(t1, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(p0, t1, g1), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    EXPECT_EQ(offersOnStack(p0).first()->getName(), QStringLiteral("Test Token Drain"));
    GameEventStorage drainGes;
    ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), drainGes), Response::RespOk);

    // Second Treasure for p0: now both Token Drain and Gated Treasure (GE2) trigger.
    Server_Card *t2 = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(t2, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(p0, t2, g2), Response::RespOk);
    EXPECT_EQ(offersOnStack(p0).size(), 2);
}

TEST_F(TokenCreatedExpendTest, TokenCreatedOnceFiresOncePerBatchAndPerLinkBatch)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *story = put(p0, "Test Story Watcher");
    ASSERT_NE(story, nullptr);

    // Non-creature token: Creature.YouOwn does not trigger.
    Server_Card *treasure = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(treasure, nullptr);
    GameEventStorage tGes;
    ASSERT_EQ(resolve(p0, treasure, tGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // Opponent creature tokens: Creature.YouOwn does not trigger.
    Server_Card *oppSpirits = put(p1, "Test Three Spirits", ZoneNames::STACK);
    ASSERT_NE(oppSpirits, nullptr);
    GameEventStorage oppGes;
    ASSERT_EQ(resolve(p1, oppSpirits, oppGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // 3 creature tokens in one step: triggers once.
    Server_Card *three = put(p0, "Test Three Spirits", ZoneNames::STACK);
    ASSERT_NE(three, nullptr);
    GameEventStorage s3;
    ASSERT_EQ(resolve(p0, three, s3), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    GameEventStorage r1;
    ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), r1), Response::RespOk);
    EXPECT_EQ(story->getCounter(story->counterIdForType(QStringLiteral("story"))), 1);

    // Two separate DB$ Token links in one spell: 2 batches -> triggers twice.
    Server_Card *twoBatches = put(p0, "Test Two Batches", ZoneNames::STACK);
    ASSERT_NE(twoBatches, nullptr);
    GameEventStorage sb;
    ASSERT_EQ(resolve(p0, twoBatches, sb), Response::RespOk);
    // G1a: the two batches' identical triggers share one token.
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    EXPECT_EQ(offersOnStack(p0).first()->getOfferCount(), 2);
}

TEST_F(TokenCreatedExpendTest, TokenCreatedOnceOnlyFirstTracksFirstBatchPerPlayerPerTurnAndUndoes)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    ASSERT_NE(put(p0, "Test First Token"), nullptr);

    // Opponent creating tokens first does not consume p0's first time.
    Server_Card *opp = put(p1, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(opp, nullptr);
    GameEventStorage oppGes;
    ASSERT_EQ(resolve(p1, opp, oppGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // p0's first token creation (3 spirits at once): triggers once.
    Server_Card *first = put(p0, "Test Three Spirits", ZoneNames::STACK);
    ASSERT_NE(first, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(p0, first, g1), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    GameEventStorage gainGes;
    ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), gainGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), 42);

    // Second token creation in the same turn: does NOT trigger OnlyFirst$ You.
    Server_Card *second = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(p0, second, g2), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // Next turn: resets, so creating a token triggers again.
    GameCommand nextTurnCmd;
    nextTurnCmd.MutableExtension(Command_NextTurn::ext);
    ResponseContainer rc(0);
    GameEventStorage turnGes;
    ASSERT_EQ(p0->processGameCommand(nextTurnCmd, rc, turnGes), Response::RespOk);

    Server_Card *nextTurnSpell = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(nextTurnSpell, nullptr);
    GameEventStorage g3;
    ASSERT_EQ(resolve(p0, nextTurnSpell, g3), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);

    // Undoing that spell restores turn history so another token creation still counts as first.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p0, undoGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());
    Server_Card *afterUndo = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(afterUndo, nullptr);
    GameEventStorage g4;
    ASSERT_EQ(resolve(p0, afterUndo, g4), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    GameEventStorage g4Trig;
    ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), g4Trig), Response::RespOk);
}

TEST_F(TokenCreatedExpendTest, TokenCreatedOnceOnlyFirstStaysSilentIfTokenWasCreatedBeforeWatcherEntered)
{
    startGame();
    Server_Player *p0 = players[0];

    // Create a token BEFORE Test First Token enters the battlefield this turn.
    Server_Card *earlySpell = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(earlySpell, nullptr);
    GameEventStorage earlyGes;
    ASSERT_EQ(resolve(p0, earlySpell, earlyGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // Now Test First Token enters, and p0 creates another token this turn: NOT the first time this turn!
    ASSERT_NE(put(p0, "Test First Token"), nullptr);
    Server_Card *lateSpell = put(p0, "Test Make Treasure", ZoneNames::STACK);
    ASSERT_NE(lateSpell, nullptr);
    GameEventStorage lateGes;
    ASSERT_EQ(resolve(p0, lateSpell, lateGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());
}

TEST_F(TokenCreatedExpendTest, ManaExpendTracksCumulativeSpellManaAcrossCastsAndUndoes)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    ASSERT_EQ(setPhase(p0, 3), Response::RespOk); // Main 1 so Sorceries can be cast
    ASSERT_NE(put(p0, "Test Expend Four"), nullptr);
    ASSERT_NE(put(p0, "Test Expend Six"), nullptr);
    Server_Card *sink = put(p0, "Test Mana Sink");
    ASSERT_NE(sink, nullptr);

    addMana(p0, QLatin1Char('C'), 4);

    // Activating a {4} ability is NOT casting a spell: neither Expend 4 nor 6 triggers.
    {
        GameCommand cmd;
        auto *act = cmd.MutableExtension(Command_ActivateAbility::ext);
        act->set_card_id(sink->getId());
        act->set_ability_index(0);
        act->set_pay_cost(true);
        ResponseContainer rc(0);
        GameEventStorage actGes;
        ASSERT_EQ(p0->processGameCommand(cmd, rc, actGes), Response::RespOk);
        EXPECT_TRUE(offersOnStack(p0).isEmpty());
        ASSERT_EQ(zone(p0, ZoneNames::STACK)->getCards().size(), 1);
        GameEventStorage sinkResolve;
        ASSERT_EQ(resolve(p0, zone(p0, ZoneNames::STACK)->getCards().first(), sinkResolve), Response::RespOk);
    }

    addMana(p0, QLatin1Char('R'), 10);

    // Cast first {1}{R} spell (total 2): below 4, nothing triggers.
    Server_Card *s1 = put(p0, "Test Two Spell", ZoneNames::STACK);
    ASSERT_NE(s1, nullptr);
    GameEventStorage p1Ges;
    ASSERT_EQ(paySpell(p0, s1, p1Ges), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());
    GameEventStorage r1Ges;
    ASSERT_EQ(resolve(p0, s1, r1Ges), Response::RespOk);

    // Cast second {1}{R} spell (total 2 -> 4): Expend 4 triggers!
    Server_Card *s2 = put(p0, "Test Two Spell", ZoneNames::STACK);
    ASSERT_NE(s2, nullptr);
    GameEventStorage p2Ges;
    ASSERT_EQ(paySpell(p0, s2, p2Ges), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    EXPECT_EQ(offersOnStack(p0).first()->getName(), QStringLiteral("Test Expend Four"));

    // Undo that mana payment: trigger offer disappears and total goes back to 2.
    GameEventStorage undoManaGes;
    ASSERT_EQ(undoMana(p0, undoManaGes), Response::RespOk);
    EXPECT_TRUE(offersOnStack(p0).isEmpty());

    // Pay s2 again (total 2 -> 4): Expend 4 triggers again!
    GameEventStorage p2AgainGes;
    ASSERT_EQ(paySpell(p0, s2, p2AgainGes), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    GameEventStorage gainGes;
    ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), gainGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), 45); // 40 + 1 (sink) + 1 (s1) + 3 (Expend 4)
    GameEventStorage r2Ges;
    ASSERT_EQ(resolve(p0, s2, r2Ges), Response::RespOk);

    // Cast third {1}{R} spell (total 4 -> 6): Expend 6 triggers, Expend 4 does NOT re-trigger!
    Server_Card *s3 = put(p0, "Test Two Spell", ZoneNames::STACK);
    ASSERT_NE(s3, nullptr);
    GameEventStorage p3Ges;
    ASSERT_EQ(paySpell(p0, s3, p3Ges), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    EXPECT_EQ(offersOnStack(p0).first()->getName(), QStringLiteral("Test Expend Six"));
    GameEventStorage hurtGes;
    ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), hurtGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p1), 38);
    GameEventStorage r3Ges;
    ASSERT_EQ(resolve(p0, s3, r3Ges), Response::RespOk);

    // Next turn: counter resets; paying a {4}{R}{R} spell crosses both 4 and 6 at once.
    GameCommand nextTurnCmd;
    nextTurnCmd.MutableExtension(Command_NextTurn::ext);
    ResponseContainer rc(0);
    GameEventStorage turnGes;
    ASSERT_EQ(p0->processGameCommand(nextTurnCmd, rc, turnGes), Response::RespOk);
    ASSERT_EQ(p1->processGameCommand(nextTurnCmd, rc, turnGes), Response::RespOk);
    ASSERT_EQ(players[2]->processGameCommand(nextTurnCmd, rc, turnGes), Response::RespOk);
    ASSERT_EQ(setPhase(p0, 3), Response::RespOk);

    addMana(p0, QLatin1Char('R'), 6);
    Server_Card *s4 = put(p0, "Test Six Spell", ZoneNames::STACK);
    ASSERT_NE(s4, nullptr);
    GameEventStorage p4Ges;
    ASSERT_EQ(paySpell(p0, s4, p4Ges), Response::RespOk);
    EXPECT_EQ(offersOnStack(p0).size(), 2);
}

TEST_F(TokenCreatedExpendTest, ManualCreateTokenTriggersWhenAutomatedAndDoesNothingWhenAutomationOff)
{
    // Automation ON: manual CreateToken triggers TokenCreated.
    startGame(false, true);
    ASSERT_NE(put(players[0], "Test Token Drain"), nullptr);
    {
        GameCommand cmd;
        auto *ct = cmd.MutableExtension(Command_CreateToken::ext);
        ct->set_zone(ZoneNames::TABLE);
        ct->set_card_name("Treasure");
        ct->set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(offersOnStack(players[0]).size(), 1);
    }

    // Tear down and restart with automation OFF: manual CreateToken offers nothing, PayCost is refused.
    delete game;
    game = nullptr;
    startGame(false, false);
    ASSERT_NE(put(players[0], "Test Token Drain"), nullptr);
    ASSERT_NE(put(players[0], "Test Expend Four"), nullptr);
    {
        GameCommand cmd;
        auto *ct = cmd.MutableExtension(Command_CreateToken::ext);
        ct->set_zone(ZoneNames::TABLE);
        ct->set_card_name("Treasure");
        ct->set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(cmd, rc, ges), Response::RespOk);
        EXPECT_TRUE(offersOnStack(players[0]).isEmpty());
    }
    Server_Card *spell = put(players[0], "Test Six Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage payGes;
    EXPECT_EQ(paySpell(players[0], spell, payGes), Response::RespFunctionNotAllowed);
}

TEST_F(TokenCreatedExpendTest, ConvokeCreatureTapsDoNotCountTowardManaExpend)
{
    startGame();
    Server_Player *p0 = players[0];
    ASSERT_EQ(setPhase(p0, 3), Response::RespOk); // Main 1 so Sorceries can be cast
    ASSERT_NE(put(p0, "Test Expend Four"), nullptr);
    Server_Card *redBird = put(p0, "Test Expend Six");
    Server_Card *bear1 = put(p0, "Test Bear");
    Server_Card *bear2 = put(p0, "Test Bear");
    Server_Card *bear3 = put(p0, "Test Bear");
    ASSERT_TRUE(redBird && bear1 && bear2 && bear3);

    // 1) Full convoke of a {3}{R} spell (0 mana from pool): 0 mana spent -> Expend 4 stays quiet.
    Server_Card *fullConvoked = put(p0, "Test Convoke Four", ZoneNames::STACK);
    ASSERT_NE(fullConvoked, nullptr);
    GameEventStorage p0Ges;
    ASSERT_EQ(paySpell(p0, fullConvoked, p0Ges,
                       {redBird->getId(), bear1->getId(), bear2->getId(), bear3->getId()}),
              Response::RespOk);
    EXPECT_TRUE(redBird->getTapped());
    EXPECT_TRUE(bear1->getTapped());
    EXPECT_TRUE(offersOnStack(p0).isEmpty());
    GameEventStorage r0Ges;
    ASSERT_EQ(resolve(p0, fullConvoked, r0Ges), Response::RespOk);

    // 2) Partial convoke: untap two bears? Use two fresh bears + {R}{R} from pool -> only 2 mana spent.
    Server_Card *bear4 = put(p0, "Test Bear");
    Server_Card *bear5 = put(p0, "Test Bear");
    ASSERT_TRUE(bear4 && bear5);
    addMana(p0, QLatin1Char('R'), 2);
    Server_Card *partialConvoked = put(p0, "Test Convoke Four", ZoneNames::STACK);
    ASSERT_NE(partialConvoked, nullptr);
    GameEventStorage p1Ges;
    ASSERT_EQ(paySpell(p0, partialConvoked, p1Ges, {bear4->getId(), bear5->getId()}), Response::RespOk);
    EXPECT_TRUE(bear4->getTapped());
    EXPECT_TRUE(bear5->getTapped());
    EXPECT_TRUE(offersOnStack(p0).isEmpty());
    GameEventStorage r1Ges;
    ASSERT_EQ(resolve(p0, partialConvoked, r1Ges), Response::RespOk);

    // 3) Spending 2 more mana on a {1}{R} spell reaches 4 total mana spent, triggering Expend 4.
    addMana(p0, QLatin1Char('R'), 2);
    Server_Card *followUp = put(p0, "Test Two Spell", ZoneNames::STACK);
    ASSERT_NE(followUp, nullptr);
    GameEventStorage p2Ges;
    ASSERT_EQ(paySpell(p0, followUp, p2Ges), Response::RespOk);
    ASSERT_EQ(offersOnStack(p0).size(), 1);
    EXPECT_EQ(offersOnStack(p0).first()->getName(), QStringLiteral("Test Expend Four"));
}

// #2102: one Command_CreateToken with count 3 makes three tokens, each in its own grid slot, each with its own create
// event and enters trigger.
TEST_F(TokenCreatedExpendTest, CreateTokenCountMakesEachTokenWithItsOwnSlotAndEntersTrigger)
{
    startGame();
    Server_Player *p0 = players[0];
    ASSERT_NE(put(p0, "Test ETB Watcher"), nullptr);

    GameEventStorage ges;
    ASSERT_EQ(createTokens(p0, "Treasure", 3, ges), Response::RespOk);
    const QList<Server_Card *> tokens = tokensOn(p0);
    ASSERT_EQ(tokens.size(), 3);
    QSet<QPair<int, int>> positions;
    for (const Server_Card *token : tokens) {
        positions.insert(qMakePair(token->getX(), token->getY()));
    }
    EXPECT_EQ(positions.size(), 3) << "each token gets its own grid slot";

    int createEvents = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_CreateToken::ext) &&
            event.GetExtension(Event_CreateToken::ext).zone_name() == ZoneNames::TABLE) {
            ++createEvents;
        }
    }
    EXPECT_EQ(createEvents, 3) << "each token has its own create event";
    EXPECT_EQ(offeredCount(p0), 3) << "each token offers its enters trigger";

    for (int i = 0; i < 3; ++i) {
        GameEventStorage triggerGes;
        ASSERT_EQ(resolve(p0, offersOnStack(p0).first(), triggerGes), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(p0), 43) << "all three enters triggers resolved";
}

// #2102: the whole count command is one undo step, so one undo takes back every token it made and their offers.
TEST_F(TokenCreatedExpendTest, CreateTokenCountIsOneUndoStep)
{
    startGame();
    Server_Player *p0 = players[0];
    ASSERT_NE(put(p0, "Test ETB Watcher"), nullptr);

    GameEventStorage createGes;
    ASSERT_EQ(createTokens(p0, "Treasure", 3, createGes), Response::RespOk);
    ASSERT_EQ(tokensOn(p0).size(), 3);
    ASSERT_EQ(offeredCount(p0), 3);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p0, undoGes), Response::RespOk);
    EXPECT_TRUE(tokensOn(p0).isEmpty()) << "one undo takes back all three tokens";
    EXPECT_TRUE(offersOnStack(p0).isEmpty()) << "and their offers";
}

// #2102: the client's count is clamped to 1..100 (an unset count is one).
TEST_F(TokenCreatedExpendTest, CreateTokenCountIsClampedToOneToAHundred)
{
    startGame(false, false); // no automation: no triggers to resolve, so this stays fast
    Server_Player *p0 = players[0];

    GameEventStorage unsetGes;
    ASSERT_EQ(createTokens(p0, "Treasure", std::nullopt, unsetGes), Response::RespOk);
    EXPECT_EQ(tokensOn(p0).size(), 1) << "an unset count is one";

    GameEventStorage zeroGes;
    ASSERT_EQ(createTokens(p0, "Treasure", 0, zeroGes), Response::RespOk);
    EXPECT_EQ(tokensOn(p0).size(), 2) << "count 0 is clamped to 1";

    GameEventStorage manyGes;
    ASSERT_EQ(createTokens(p0, "Treasure", 101, manyGes), Response::RespOk);
    EXPECT_EQ(tokensOn(p0).size(), 102) << "count 101 is clamped to 100";
}

// #2102: ATTACH_TO and TRANSFORM_INTO handle one card, so a count above 1 is refused and nothing is made or replaced.
TEST_F(TokenCreatedExpendTest, CreateTokenCountAboveOneIsRefusedForTargetModes)
{
    startGame(false, false);
    Server_Player *p0 = players[0];
    Server_Card *bear = put(p0, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int before = zone(p0, ZoneNames::TABLE)->getCards().size();

    for (const auto mode : {Command_CreateToken::ATTACH_TO, Command_CreateToken::TRANSFORM_INTO}) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_name("Treasure");
        cmd->set_destroy_on_zone_change(true);
        cmd->set_count(2);
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(bear->getId());
        cmd->set_target_mode(mode);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p0->processGameCommand(command, rc, ges), Response::RespFunctionNotAllowed);
        EXPECT_EQ(zone(p0, ZoneNames::TABLE)->getCards().size(), before) << "nothing is made or replaced";
        EXPECT_NE(zone(p0, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    }
}

// #2102: the undo label names how many tokens the command made.
TEST_F(TokenCreatedExpendTest, CreateTokenUndoLabelNamesTheCount)
{
    startGame(false, false);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateToken::ext);
    cmd->set_card_name("Treasure");
    const auto label = [&] { return undoentries::labelForCommand(game, players[0]->getPlayerId(), command); };
    EXPECT_EQ(label(), QStringLiteral("Create token: Treasure"));
    cmd->set_count(3);
    EXPECT_EQ(label(), QStringLiteral("Create 3 tokens: Treasure"));
    cmd->set_count(101);
    EXPECT_EQ(label(), QStringLiteral("Create 100 tokens: Treasure"));
}

} // namespace

// cockatrice-commander#1199: a Treasure made by a script effect is named "Treasure Token", which is not a cardsfolder
// card. Its mana ability comes from its token script, and tapping it sacrifices it.
TEST_F(TokenCreatedExpendTest, AScriptMadeTreasureTapsForManaAndIsSacrificed)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *spell = put(p0, "Test Make Real Treasure", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage made;
    ASSERT_EQ(resolve(p0, spell, made), Response::RespOk);
    Server_Card *treasure = nullptr;
    for (Server_Card *card : zone(p0, ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Treasure Token")) {
            treasure = card;
        }
    }
    ASSERT_NE(treasure, nullptr);
    const int treasureId = treasure->getId();

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_TapForMana::ext);
    cmd->set_card_id(treasureId);
    cmd->set_ability_index(-1);
    cmd->add_choice("G");
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = p0->processGameCommand(command, rc, ges);
    const auto *re = dynamic_cast<const Response_TapForMana *>(rc.getResponseExtension());
    ASSERT_EQ(code, Response::RespOk) << (re ? re->reason() : std::string("no response"));
    EXPECT_EQ(p0->getCounters().value(ManaTapper::counterIdFor(p0, QLatin1Char('G')))->getCount(), 1);
    EXPECT_EQ(zone(p0, ZoneNames::TABLE)->getCard(treasureId), nullptr) << "the Treasure is sacrificed";
}

// cockatrice-commander#1199: asked about that Treasure by its card id, the server describes the token's own script, so
// the client learns it has a mana ability. By name alone there is no such card.
TEST_F(TokenCreatedExpendTest, CardSupportDescribesAScriptMadeTokenByItsCardId)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *spell = put(p0, "Test Make Real Treasure", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage made;
    ASSERT_EQ(resolve(p0, spell, made), Response::RespOk);
    Server_Card *treasure = nullptr;
    for (Server_Card *card : zone(p0, ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Treasure Token")) {
            treasure = card;
        }
    }
    ASSERT_NE(treasure, nullptr);

    auto ask = [p0](std::optional<int> cardId) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_QueryCardSupport::ext);
        cmd->set_card_name("Treasure Token");
        if (cardId) {
            cmd->set_card_id(*cardId);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p0->processGameCommand(command, rc, ges), Response::RespOk);
        const auto *re = dynamic_cast<const Response_CardSupport *>(rc.getResponseExtension());
        return re ? *re : Response_CardSupport();
    };
    const Response_CardSupport byName = ask(std::nullopt);
    EXPECT_EQ(byName.status(), Response_CardSupport::NO_SCRIPT);

    const Response_CardSupport byId = ask(treasure->getId());
    ASSERT_EQ(byId.abilities_size(), 1);
    EXPECT_TRUE(byId.abilities(0).is_mana_ability());
    EXPECT_NE(byId.status(), Response_CardSupport::NO_SCRIPT);
}
