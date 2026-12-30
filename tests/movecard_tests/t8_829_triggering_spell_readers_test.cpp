/** @file t8_829_triggering_spell_readers_test.cpp
 *  @brief t8-324: `Count$Bargain.A.B`, `Collected$Amount` read as "was evidence collected", and `AffectedX` over the
 *         Equipment attached to each affected creature. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/pt_static.h>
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

const char *kSprite = "Name:Test Sprite\nManaCost:2 U\nTypes:Creature Faerie\nPT:2/2\n"
                      "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                      "Cost$ CollectEvidence<6>\n"
                      "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                      "Execute$ TrigGain\n"
                      "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1 | SubAbility$ DBMore\n"
                      "SVar:DBMore:DB$ GainLife | LifeAmount$ 10 | ConditionDefined$ CastSA>Collected | "
                      "ConditionPresent$ Card\n";
const char *kFalcon = "Name:Test Falcon\nManaCost:2 W W\nTypes:Creature Bird\nPT:4/3\n"
                      "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                      "Cost$ CollectEvidence<5>\n"
                      "T:Mode$ ChangesZone | Origin$ Any | CheckSVar$ X | Destination$ Battlefield | "
                      "ValidCard$ Card.Self | Execute$ TrigGain\n"
                      "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\nSVar:X:CastSA>Collected$Amount\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sprite", "Test Falcon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}
class T8829Test : public ::testing::Test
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
        server.library.addScript("sprite", kSprite);
        server.library.addScript("falcon", kFalcon);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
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

    /// Moves @p card from the hand to the battlefield by command, so its enters trigger is offered.
    static void enter(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Answers the open "was the additional cost paid?" prompt with option @p index (0 paid, 1 not paid); negative
    /// cancels it.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }
};

const char *kOwnCost = "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                       "Cost$ CollectEvidence<6>\n";

QString sprite()
{
    return QStringLiteral("Name:Test Sprite\nManaCost:2 U\nTypes:Creature Faerie\nPT:2/2\n") + kOwnCost +
           "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigTap\n"
           "SVar:TrigTap:DB$ Tap | ValidTgts$ Creature | SubAbility$ DBStun\n"
           "SVar:DBStun:DB$ PutCounter | Defined$ Targeted | CounterType$ STUN | CounterNum$ 1 | "
           "ConditionDefined$ CastSA>Collected | ConditionPresent$ Card\n";
}

QString falcon()
{
    return QStringLiteral("Name:Test Falcon\nManaCost:2 W W\nTypes:Creature Bird\nPT:4/3\n") + kOwnCost +
           "T:Mode$ ChangesZone | Origin$ Any | CheckSVar$ X | Destination$ Battlefield | ValidCard$ Card.Self | "
           "Execute$ TrigGain\n"
           "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2\nSVar:X:CastSA>Collected$Amount\n";
}

QStringList reasonsOf(const QString &script)
{
    const rules::CardFace face = rules::CardScript::parse(script).faces.first();
    const rules::FaceSupport support = rules::checkSupport(face);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

} // namespace

TEST(T8829TriggeringSpellReaders, CollectedGateOnALinkIsSupported)
{
    EXPECT_EQ(reasonsOf(sprite()), QStringList{});
    EXPECT_TRUE(rules::readsOptionalCostPaid(rules::CardScript::parse(sprite()).faces.first()));
}

TEST(T8829TriggeringSpellReaders, CollectedAmountInATriggerCheckStaysRefused)
{
    // The enters trigger's own `CheckSVar$` is judged when the trigger is offered, from a board that does not carry the
    // caster's answer, so reading it there would run the trigger when evidence was not collected.
    EXPECT_FALSE(reasonsOf(falcon()).isEmpty());
    EXPECT_FALSE(rules::CountExpr::parseAmount("X", {{"X", "CastSA>Collected$Amount"}}).isSupported());
}

TEST(T8829TriggeringSpellReaders, OtherCastSAPropertiesStayRefused)
{
    EXPECT_FALSE(rules::CountExpr::parseAmount("X", {{"X", "CastSA>Foo$Amount"}}).isSupported());
}

TEST(T8829TriggeringSpellReaders, GateIsReadAsPaid)
{
    const rules::ScriptAbility link =
        rules::ScriptAbility::parse("DB$ Draw | ConditionDefined$ CastSA>Collected | ConditionPresent$ Card");
    EXPECT_EQ(rules::optionalPaidGateOf(link), rules::OptionalPaidGate::IfPaid);
    const rules::ScriptAbility bare = rules::withoutOptionalPaidGate(link);
    EXPECT_FALSE(bare.has(QStringLiteral("ConditionDefined")));
    EXPECT_FALSE(bare.has(QStringLiteral("ConditionPresent")));
    // Another compare is not this gate.
    EXPECT_EQ(rules::optionalPaidGateOf(rules::ScriptAbility::parse(
                  "DB$ Draw | ConditionDefined$ CastSA>Collected | ConditionPresent$ Card | ConditionCompare$ EQ0")),
              rules::OptionalPaidGate::None);
}

/// Casts @p name with @p paid already recorded on it (-1: nobody recorded it), lets it resolve onto the battlefield and
/// runs its enters trigger. Returns the life total afterwards, and the result of the trigger's resolve through @p rc.
TEST_F(T8829Test, EntersTriggerReadsTheRecordedAnswerAndUndoes)
{
    struct Row
    {
        const char *name;
        int paid;
        int life;
    };
    for (const Row &row : {Row{"Test Sprite", 1, 51}, Row{"Test Sprite", 0, 41}}) {
        startGame();
        Server_Player *p = players[0];
        Server_Card *spell = put(p, row.name, ZoneNames::HAND);
        spell->setOptionalCostPaid(row.paid);
        enter(p, spell);
        Server_Card *offer = nullptr;
        for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
            offer = card->isOfferedTrigger() ? card : offer;
        }
        if (offer) {
            GameEventStorage ges;
            EXPECT_EQ(resolve(p, offer, ges), Response::RespOk);
        }
        EXPECT_EQ(p->getLifeTotal(), row.life) << row.name << " " << row.paid;
        if (offer && row.life != 40) {
            EXPECT_EQ(undoResolve(p), Response::RespOk);
            EXPECT_EQ(p->getLifeTotal(), 40) << row.name << " " << row.paid;
        }
        delete game;
        game = nullptr;
    }
}

TEST_F(T8829Test, UnrecordedAnswerNeverRunsTheGatedPart)
{
    startGame();
    Server_Player *p = players[0];
    enter(p, put(p, "Test Sprite", ZoneNames::HAND));
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            GameEventStorage ges;
            resolve(p, card, ges);
        }
    }
    EXPECT_LT(p->getLifeTotal(), 50); // the +10 gated on the unknown answer did not run
}

TEST_F(T8829Test, ResolvingThePermanentSpellAsksAndTheEntersTriggerReadsTheAnswer)
{
    struct Row
    {
        int option;
        int life;
    };
    for (const Row &row : {Row{0, 51}, Row{1, 41}}) {
        startGame();
        Server_Player *p = players[0];
        Server_Card *spell = put(p, "Test Sprite", ZoneNames::STACK);
        GameEventStorage ges;
        {
            GameCommand command;
            command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
            ResponseContainer rc(0);
            ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
        }
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the evidence question is asked";
        {
            GameCommand command;
            auto *response = command.MutableExtension(Command_PromptResponse::ext);
            response->set_prompt_id(game->getPendingResolve()->promptId);
            response->add_option(row.option);
            ResponseContainer rc(0);
            ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
        }
        EXPECT_EQ(spell->getOptionalCostPaid(), row.option == 0 ? 1 : 0);
        Server_Card *offer = nullptr;
        for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
            offer = card->isOfferedTrigger() ? card : offer;
        }
        ASSERT_NE(offer, nullptr);
        EXPECT_EQ(resolve(p, offer, ges), Response::RespOk);
        EXPECT_EQ(p->getLifeTotal(), row.life);
        EXPECT_EQ(undoResolve(p), Response::RespOk);
        EXPECT_EQ(p->getLifeTotal(), 40);
        EXPECT_EQ(undoResolve(p), Response::RespOk);
        EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
        EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "undo restores the unanswered state";
        delete game;
        game = nullptr;
    }
}
