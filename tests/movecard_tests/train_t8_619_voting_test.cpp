/** @file train_t8_619_voting_test.cpp
 *  @brief T8-619: voting leftovers. Made-up scripts from the real cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}
} // namespace

// Bustle: a sorcery's PumpAll followed by an optional turn-face-up pick among your face-down creatures.
TEST(T8_619Voting, BustleTurnFaceUpPickIsSupported)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:B\nManaCost:4 RG RG\nTypes:Sorcery\n"
                       "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +2 | NumDef$ +2 | KW$ Trample | "
                       "SubAbility$ DBTurnFaceUp\n"
                       "SVar:DBTurnFaceUp:DB$ SetState | Optional$ True | Choices$ Creature.faceDown+YouCtrl | "
                       "ChoiceTitle$ Select a face-down creature you control | Mode$ TurnFaceUp\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Ugin's Mastery: the same pick as an attack trigger behind a CheckSVar gate.
TEST(T8_619Voting, UginsMasteryAttackTriggerTurnFaceUpIsSupported)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:U\nManaCost:4\nTypes:Enchantment\n"
        "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | Execute$ TrigState | "
        "TriggerZones$ Battlefield | CheckSVar$ PackTactics | SVarCompare$ GE6 | NoResolvingCheck$ True\n"
        "SVar:TrigState:DB$ SetState | Choices$ Creature.faceDown+YouCtrl | ChoiceTitle$ Select | Mode$ TurnFaceUp\n"
        "SVar:PackTactics:Count$Valid Creature.attacking$CardPower\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// A Choices pick on any other SetState mode has no plan on the server and stays refused.
TEST(T8_619Voting, ChoicesPickOnOtherSetStateModesStaysRefused)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                                   "A:SP$ SetState | Choices$ Creature.faceDown+YouCtrl | Mode$ Transform\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:SetState.Choices"))) << reasons.join(", ").toStdString();
}

// Mode$ Vote triggers (Erestor of the Council, Grudge Keeper, Model of Unity) need an event fired when a vote ends
// and the voted-same / voted-different player sets; neither exists, so the mode stays refused rather than accepted
// as a trigger that could never fire.
TEST(T8_619Voting, VoteTriggerStaysRefusedUntilTheServerFiresIt)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:G\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/1\n"
                       "T:Mode$ Vote | TriggerZones$ Battlefield | Execute$ TrigLoseLife | List$ OppVotedDiff\n"
                       "SVar:TrigLoseLife:DB$ LoseLife | Defined$ TriggeredOpponentVotedDiff | LifeAmount$ 2\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger:Vote"))) << reasons.join(", ").toStdString();
}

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1\n"},
    // Ugin's Mastery's attack-trigger link as a spell; its script has no Optional$.
    {"pick", "Name:Test Pick\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ SetState | Choices$ Creature.faceDown+YouCtrl | ChoiceTitle$ Select | Mode$ TurnFaceUp\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bolt", "Test Pick"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class VotingGameTest : public ::testing::Test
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
        game->setActivePhase(3);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    Server_CardZone *zone(const char *name) const
    {
        return players[0]->getZones().value(name);
    }

    Server_Card *put(const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, zone(to), 0, 0), Response::RespOk);
                return zone(to)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A face-down permanent as a manifest leaves it: through the stack, face down.
    Server_Card *faceDownOnTable(const QString &name)
    {
        Server_Card *card = put(name, ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        auto *moved = cmd->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        moved->set_face_down(true);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(ZoneNames::TABLE)->getCard(card->getId());
    }

    Response::ResponseCode castPick()
    {
        Server_Card *spell = put(QStringLiteral("Test Pick"), ZoneNames::STACK);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answer(const QList<unsigned> &options)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }
};
} // namespace

// Ugin's Mastery's script omits Optional$ but the Oracle says "you may": a lone face-down creature is not turned over
// without asking, and the caster can decline.
TEST_F(VotingGameTest, ALoneFaceDownCreatureIsOfferedNotTurnedUpAndMayBeDeclined)
{
    Server_Card *bear = faceDownOnTable(QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(bear->getFaceDown());
    ASSERT_EQ(castPick(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0);
    EXPECT_TRUE(bear->getFaceDown());
    ASSERT_EQ(answer({}), Response::RespOk);
    EXPECT_TRUE(bear->getFaceDown());
}

TEST_F(VotingGameTest, AcceptingTheOfferTurnsItUpAndUndoTurnsItBackDown)
{
    Server_Card *bear = faceDownOnTable(QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castPick(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_FALSE(bear->getFaceDown());
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_TRUE(bear->getFaceDown());
}

// CR 701.34f / 708.8: a manifested instant or sorcery card is never turned face up.
TEST_F(VotingGameTest, AManifestedInstantStaysFaceDownWhenPicked)
{
    Server_Card *bolt = faceDownOnTable(QStringLiteral("Test Bolt"));
    ASSERT_NE(bolt, nullptr);
    ASSERT_TRUE(bolt->getFaceDown());
    ASSERT_EQ(castPick(), Response::RespOk);
    if (game->getPendingResolve()) {
        ASSERT_EQ(answer({0}), Response::RespOk);
    }
    EXPECT_TRUE(bolt->getFaceDown());
}
