/** @file train_t8_600_phasing_and_play_from_elsewhere_filters_test.cpp
 *  @brief T8-600: Press the Enemy's `ValidSA$ Instant.cmcLEZ,Sorcery.cmcLEZ` (Z = SVar$X/Plus.Y over
 *         SpellTargeted$CardManaCostLKI and Targeted$CardManaCostLKI), run through a Play link after a bounce.
 *         Twinning Glass is covered by train_t8_496 (its Play.Valid line is accepted and cast).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/rules/zone_move_spec.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                reasons += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()) + '\n';
            }
        }
    }
    QString reasons;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kPress =
    "Name:Test Press\nManaCost:2 U U\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand+OppCtrl,Card.inZoneStack+OppCtrl | TgtZone$ "
    "Stack,Battlefield | "
    "Origin$ Battlefield,Stack | Destination$ Hand | SubAbility$ DBMayPlay\n"
    "SVar:DBMayPlay:DB$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Instant.cmcLEZ,Sorcery.cmcLEZ | "
    "WithoutManaCost$ True | Optional$ True\n"
    "SVar:X:SpellTargeted$CardManaCostLKI\nSVar:Y:Targeted$CardManaCostLKI\nSVar:Z:SVar$X/Plus.Y\n";

const char *kScripts[][2] = {
    {"press", kPress},
    {"bear2", "Name:Test Bear Two\nManaCost:1 1\nTypes:Creature Bear\nPT:2/2\n"},
    {"mid", "Name:Test Mid\nManaCost:1 1 1\nTypes:Instant\nA:SP$ GainLife | Cost$ 3 | LifeAmount$ 1\n"},
    {"xspell", "Name:Test Xspell\nManaCost:X 1\nTypes:Instant\nA:SP$ GainLife | Cost$ X 1 | LifeAmount$ 1\n"},
    {"small", "Name:Test Small\nManaCost:1\nTypes:Instant\nA:SP$ GainLife | Cost$ 1 | LifeAmount$ 1\n"},
    {"big", "Name:Test Big\nManaCost:4\nTypes:Sorcery\nA:SP$ GainLife | Cost$ 4 | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Press", "Test Bear Two", "Test Mid", "Test Small", "Test Big", "Test Xspell"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PressTheEnemyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *card : zone(player, to)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Card *source, Server_Player *to, const char *toZone, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_target_card_id(target->getId());
        return send(players[0], command);
    }

    Response::ResponseCode resolveCmd(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(players[0], command);
    }

    /// Answers every pending prompt with its first option (yes / the first card).
    void answerAll(int option = 0)
    {
        for (int i = 0; i < 6 && game->getPendingResolve(); ++i) {
            Command_PromptResponse answer;
            answer.set_prompt_id(game->getPendingResolve()->promptId);
            answer.add_option(option);
            GameEventStorage ges;
            players[0]->cmdPromptResponse(answer, rc, ges);
            ges.sendToGame(game);
        }
    }

    /// Casts Press on @p target (an arrow to @p targetZone), with a Small and a Big in hand, and resolves it.
    void pressAndResolve(Server_Card *target, Server_Player *targetOwner, const char *targetZone, int option = 0)
    {
        Server_Card *press = place(players[0], "Test Press", ZoneNames::HAND);
        ASSERT_NE(press, nullptr);
        small = place(players[0], "Test Small", ZoneNames::HAND);
        big = place(players[0], "Test Big", ZoneNames::HAND);
        ASSERT_NE(small, nullptr);
        ASSERT_NE(big, nullptr);
        ASSERT_EQ(moveCmd(players[0], press, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        ASSERT_EQ(arrowCmd(press, targetOwner, targetZone, target), Response::RespOk);
        ASSERT_EQ(resolveCmd(press), Response::RespOk);
        answerAll(option);
    }

    Server_Card *small = nullptr;
    Server_Card *big = nullptr;
};

TEST(PressTheEnemySupportTest, TheScriptIsFullySupportedAndSpellTargetedIsAList)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kPress)).faces[0]);
    for (const auto &ability : s.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
    }
    EXPECT_TRUE(rules::CountExpr::parseAmount(
                    QStringLiteral("Z"),
                    {{"X", "SpellTargeted$CardManaCostLKI"}, {"Y", "Targeted$CardManaCostLKI"}, {"Z", "SVar$X/Plus.Y"}})
                    .isSupported());
}

TEST(PressTheEnemySupportTest, TargetedStillReadsATargetedSpellWithoutSpellTargeted)
{
    // Illumination / Essence Backlash: `Targeted$` alone means the targeted spell, not 0.
    rules::CardFacts spell;
    spell.cmcKnown = true;
    spell.cmc = 3;
    spell.powerKnown = true;
    spell.power = 3;
    rules::BoardView board;
    board.chainTargetsKnown = true;
    board.spellTargetedCard = spell;
    EXPECT_EQ(rules::CountExpr::parseAmount(QStringLiteral("Targeted$CardManaCost"), {}).evaluate(board), 3);
    EXPECT_EQ(rules::CountExpr::parseAmount(QStringLiteral("Targeted$CardPower"), {}).evaluate(board), 3);
    // With SpellTargeted$ in the same expression the two stay split, so the spell counts once.
    const QMap<QString, QString> sum = {
        {"X", "SpellTargeted$CardManaCostLKI"}, {"Y", "Targeted$CardManaCostLKI"}, {"Z", "SVar$X/Plus.Y"}};
    EXPECT_EQ(rules::CountExpr::parseAmount(QStringLiteral("Z"), sum).evaluate(board), 3);
}

TEST_F(PressTheEnemyTest, ABouncedPermanentSetsTheCeilingToItsManaValueOnce)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear Two", ZoneNames::TABLE); // mana value 2
    ASSERT_NE(bear, nullptr);
    pressAndResolve(bear, players[1], ZoneNames::TABLE);
    EXPECT_EQ(bear->getZone(), zone(players[1], ZoneNames::HAND)) << "the target was bounced";
    EXPECT_EQ(small->getZone(), zone(players[0], ZoneNames::STACK))
        << "mana value 1 <= 2: cast free; " << uis[0]->reasons.toStdString();
    EXPECT_EQ(big->getZone(), zone(players[0], ZoneNames::HAND)) << "mana value 4 > 2: counted once, not twice";
}

TEST_F(PressTheEnemyTest, ABouncedSpellSetsTheCeilingToItsManaValueOnce)
{
    startGame();
    Server_Card *mid = place(players[1], "Test Mid", ZoneNames::STACK); // mana value 3
    ASSERT_NE(mid, nullptr);
    pressAndResolve(mid, players[1], ZoneNames::STACK);
    EXPECT_EQ(mid->getZone(), zone(players[1], ZoneNames::HAND)) << "the spell was returned to its owner's hand";
    EXPECT_EQ(small->getZone(), zone(players[0], ZoneNames::STACK))
        << "mana value 1 <= 3: cast free; " << uis[0]->reasons.toStdString();
    EXPECT_EQ(big->getZone(), zone(players[0], ZoneNames::HAND)) << "mana value 4 > 3: counted once, not twice";
}

TEST_F(PressTheEnemyTest, AnXSpellOnTheStackCountsTheXItWasCastFor)
{
    startGame();
    Server_Card *x = place(players[1], "Test Xspell", ZoneNames::STACK); // {X}{1}
    ASSERT_NE(x, nullptr);
    x->setXPaid(3); // CR 202.3e: mana value 4 on the stack, not 1
    pressAndResolve(x, players[1], ZoneNames::STACK);
    EXPECT_EQ(x->getZone(), zone(players[1], ZoneNames::HAND));
    EXPECT_EQ(big->getZone(), zone(players[0], ZoneNames::STACK))
        << "mana value 4 <= 4 (X=3 counted): cast free; " << uis[0]->reasons.toStdString();
}

TEST_F(PressTheEnemyTest, DecliningTheOptionalCastLeavesBothCardsInHand)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear Two", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    pressAndResolve(bear, players[1], ZoneNames::TABLE, 1); // "No"
    EXPECT_EQ(bear->getZone(), zone(players[1], ZoneNames::HAND)) << "the bounce still happens";
    EXPECT_EQ(small->getZone(), zone(players[0], ZoneNames::HAND)) << "declined: nothing is cast";
    EXPECT_EQ(big->getZone(), zone(players[0], ZoneNames::HAND));
}

TEST(PressTheEnemySupportTest, SpellTargetedCountsAsUsingTheTarget)
{
    const auto expr = rules::CountExpr::parseAmount(QStringLiteral("SpellTargeted$CardManaCostLKI"), {});
    EXPECT_TRUE(expr.usesTarget());
    EXPECT_TRUE(expr.usesTargetBeyondController());
}

} // namespace
