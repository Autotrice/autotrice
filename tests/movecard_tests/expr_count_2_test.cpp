/** @file expr_count_2_test.cpp
 *  @brief EXPR-COUNT-2: X/X tokens (`TokenPower$`/`TokenToughness$`, Abzan Monument) and `NumAtt$ Double`
 *         (Bulk Up), with undo and automation off.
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
#include <QProcessEnvironment>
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp when this test is grouped, and by the linked server library when
// it is built standalone; this file only points it at the fixture's RNG.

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
// Forge-syntax lines (Abzan Monument's ETB search trigger left out: it plays no part here).
const char *kScripts[][2] = {
    {"abzan",
     "Name:Test Artifact Alpha\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ Token | Cost$ 1 W B G T Sac<1/CARDNAME> | TokenPower$ X | TokenToughness$ X | TokenScript$ w_x_x_spirit | "
     "TokenOwner$ You | SorcerySpeed$ True | SpellDescription$ Create an X/X white Spirit creature token, where X is "
     "the "
     "greatest toughness among creatures you control. Activate only as a sorcery.\n"
     "SVar:X:Count$Valid Creature.YouCtrl$GreatestCardToughness\n"},
    {"bulk", "Name:Test Instant Bravo\nManaCost:1 R\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ Double | StackDescription$ REP target creature_{c:Targeted} | "
             "SpellDescription$ Double target creature's power until end of turn.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:2 W\nTypes:Creature Wall\nPT:0/5\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:3/4\n"},
    // P7a: every amount below is a count expression over the board, worked out when the link resolves.
    {"searchx", "Name:Test Search X\nManaCost:1 G\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ X\n"
                "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"digx", "Name:Test Dig X\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Dig | DigNum$ X | ChangeNum$ 1 | NoReveal$ True | DestinationZone$ Exile | "
             "RestRandomOrder$ True\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"surveilx", "Name:Test Surveil X\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ Surveil | Amount$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"damagex", "Name:Test Damage X\nManaCost:R\nTypes:Instant\n"
                "A:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"damagestack", "Name:Test Damage Stack\nManaCost:R\nTypes:Instant\n"
                    "A:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ X\nSVar:X:Count$ValidStack Card\n"},
    {"incubatex", "Name:Test Incubate X\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ Incubate | Amount$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"storecalc", "Name:Test Store Calc\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ StoreSVar | SVar$ Y | Type$ Calculate | Expression$ X/Times.2 | SubAbility$ DBInc\n"
                  "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Number$0\nSVar:Z:Number$0\n"
                  "SVar:DBInc:DB$ StoreSVar | SVar$ Z | Type$ CountSVar | Expression$ Y/Plus.1 | SubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | LifeAmount$ Z\n"},
    {"island", "Name:Island\nManaCost:\nTypes:Basic Land Island\n"},
    {"targetmax", "Name:Test Target Max\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ Pump | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X | NumAtt$ +1\n"
                  "SVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Artifact Alpha", "Test Instant Bravo", "Test Wall", "Test Golem", "Test Search X",
                             "Test Dig X", "Test Surveil X", "Test Damage X", "Test Damage Stack", "Test Incubate X",
                             "Test Store Calc", "Test Target Max"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExprCount2Test : public ::testing::Test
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
        server.library.addTokenScript(
            "w_x_x_spirit", "Name:Spirit Token\nManaCost:no cost\nTypes:Creature Spirit\nPT:*/*\nColors:white\n");
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian",
                                      "Name:Incubator Token\nManaCost:no cost\nTypes:Artifact Incubator\nOracle:\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    bool automate = true;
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameEventStorage ges;
        return resolve(player, card, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QList<Server_Card *> spirits(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == QLatin1String("w_x_x_spirit")) {
                out.append(card);
            }
        }
        return out;
    }

    static QList<Server_Card *> tokens(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (!card->getTokenScript().isEmpty()) {
                out.append(card);
            }
        }
        return out;
    }

    static int lifeOf(const Server_Player *player)
    {
        const Server_Counter *life = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return life ? life->getCount() : 0;
    }

    static int plus(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The first prompt question a command sent.
    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// The notices a command sent, for a failure message.
    static QString noticesOf(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                out.append(QStringLiteral("%1: %2").arg(QString::fromStdString(notice.card_name()),
                                                        QString::fromStdString(notice.reason())));
            }
        }
        return out.join(QLatin1Char('\n'));
    }

    int powerBonusOn(const Server_Card *card) const
    {
        int sum = 0;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            sum += buff.targetCardId == card->getId() ? buff.addPower : 0;
        }
        return sum;
    }

    /// Abzan Monument on the table with the given creatures, its ability on the stack, resolved.
    Response::ResponseCode monument(const QStringList &creatures)
    {
        for (const QString &name : creatures) {
            put(players[0], name, ZoneNames::TABLE);
        }
        Server_Card *artifact = put(players[0], QStringLiteral("Test Artifact Alpha"), ZoneNames::TABLE);
        if (activate(players[0], artifact, 0) != Response::RespOk) {
            return Response::RespContextError;
        }
        Server_Card *token = stackTop(players[0]);
        return token ? resolve(players[0], token) : Response::RespContextError;
    }
};

} // namespace

TEST_F(ExprCount2Test, AbzanMonumentMakesAnXXSpiritFromTheGreatestToughness)
{
    startGame();
    ASSERT_EQ(monument({QStringLiteral("Test Bear"), QStringLiteral("Test Wall")}), Response::RespOk);
    const QList<Server_Card *> made = spirits(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getPT(), QStringLiteral("5/5")); // the wall's toughness, not the bear's
}

TEST_F(ExprCount2Test, AbzanMonumentWithNoCreaturesMakesAZeroZeroSpirit)
{
    startGame();
    ASSERT_EQ(monument({}), Response::RespOk);
    const QList<Server_Card *> made = spirits(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getPT(), QStringLiteral("0/0"));
}

TEST_F(ExprCount2Test, UndoRemovesTheXXSpirit)
{
    startGame();
    ASSERT_EQ(monument({QStringLiteral("Test Golem")}), Response::RespOk);
    ASSERT_EQ(spirits(players[0]).size(), 1);
    EXPECT_EQ(spirits(players[0])[0]->getPT(), QStringLiteral("4/4"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(spirits(players[0]).isEmpty());
}

TEST_F(ExprCount2Test, BulkUpDoublesTheTargetsPower)
{
    startGame();
    Server_Card *golem = put(players[0], QStringLiteral("Test Golem"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Instant Bravo"), ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(powerBonusOn(golem), 3); // 3 power doubled: +3/+0
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(powerBonusOn(golem), 0);
}

TEST_F(ExprCount2Test, BulkUpOnAZeroPowerCreatureGivesNothing)
{
    startGame();
    Server_Card *wall = put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Instant Bravo"), ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, wall), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(powerBonusOn(wall), 0);
}

TEST_F(ExprCount2Test, AutomationOffLeavesBothManual)
{
    automate = false;
    startGame();
    Server_Card *golem = put(players[0], QStringLiteral("Test Golem"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Instant Bravo"), ZoneNames::STACK);
    arrow(players[0], spell, golem);
    resolve(players[0], spell);
    EXPECT_EQ(powerBonusOn(golem), 0);
    monument({});
    EXPECT_TRUE(spirits(players[0]).isEmpty());
}

// P7a: the seven amount sites all read the shared expression evaluator when the link resolves, not a literal.
TEST_F(ExprCount2Test, ChangeZoneChangeNumIsACountExpression)
{
    startGame();
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Search X"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int before = hand->getCards().size();
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    ASSERT_EQ(code, Response::RespOk) << noticesOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().max(), 2u); // one per creature on the board
    GameEventStorage picked;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, picked), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), before + 1);
}

TEST_F(ExprCount2Test, DigNumIsACountExpression)
{
    startGame();
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Dig X"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    ASSERT_EQ(code, Response::RespOk) << noticesOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PendingResolve *prompt = game->getPendingResolve();
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(prompt->spec.max, 1); // takes one of the two cards it dug
    EXPECT_EQ(prompt->spec.options.size(), 2);
}

TEST_F(ExprCount2Test, SurveilAmountIsACountExpression)
{
    startGame();
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Surveil X"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    ASSERT_EQ(code, Response::RespOk) << noticesOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PendingResolve *prompt = game->getPendingResolve();
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(prompt->spec.max, 2); // surveils two cards
    EXPECT_EQ(prompt->spec.options.size(), 2);
}

TEST_F(ExprCount2Test, DealDamageNumDmgIsACountExpressionAndUndoes)
{
    startGame();
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Damage X"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 38); // two creatures: 2 damage
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 40);
}

TEST_F(ExprCount2Test, IncubateAmountIsACountExpressionAndUndoes)
{
    startGame();
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Incubate X"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    const QList<Server_Card *> made = tokens(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getTokenScript(), QStringLiteral("incubator_c_0_0_a_phyrexian"));
    EXPECT_EQ(plus(made[0]), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tokens(players[0]).isEmpty());
}

TEST_F(ExprCount2Test, StoreSVarCalculateFeedsTheNextLinkAndUndoes)
{
    startGame();
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Store Calc"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    ASSERT_EQ(code, Response::RespOk) << noticesOf(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), 43); // X = 1 creature, Y = X * 2, Z = Y + 1, gained as life
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), 40);
}

TEST_F(ExprCount2Test, TargetMaxIsACountExpression)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *wall = put(players[0], QStringLiteral("Test Wall"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Target Max"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, wall), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(powerBonusOn(bear), 1);
    EXPECT_EQ(powerBonusOn(wall), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(powerBonusOn(bear), 0);
    EXPECT_EQ(powerBonusOn(wall), 0);
}

// Count$ValidStack counts the stack objects (the resolving spell included), which a TargetMax$ X reads.
TEST_F(ExprCount2Test, DealDamageNumDmgCountsTheStack)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Damage Stack"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    put(players[0], QStringLiteral("Test Wall"), ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 37); // the damage spell and two other stack objects
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 40);
}
