/** @file t8_094_copies_and_tokens_small_single_effect_pieces_test.cpp
 *  @brief Copies and tokens: CopyPermanent AddColors$, attacking populate / remembered / selector copies and a Clone
 *         GainThisAbility$ with a temporary duration. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Referenced by the server_remote library; each fixture points it at its own RNG.
RNG_Abstract *rng = nullptr;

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

const char *kScripts[][2] = {
    // A colourless artifact that enters as a token copy of itself, adding Red to the copy's colours.
    {"banner",
     "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigCopy | "
     "TriggerDescription$ When this enters, copy it.\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | AddColors$ Red\n"},
    // A land that becomes a copy of a target land until end of turn, keeping the ability that made it.
    {"stage",
     "Name:Test Stage\nManaCost:\nTypes:Land\n"
     "A:AB$ Clone | Cost$ 2 T | ValidTgts$ Land | Duration$ UntilEndOfTurn | GainThisAbility$ True\n"},
    {"forest", "Name:Test Forest\nManaCost:\nTypes:Land Forest\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Banner", "main");
        deck.addCard("Test Stage", "main");
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8094CopiesTest : public ::testing::Test
{
public:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
                ges.sendToGame(game);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves a card from hand to the battlefield by a client command, so its enters trigger fires.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = nullptr;
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            if (c->getName() == name) {
                card = c;
                break;
            }
        }
        if (!card) {
            card = put(player, name, ZoneNames::HAND);
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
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
};

TEST_F(T8094CopiesTest, AddColorsAddsToTheCopiedColorsAndUndoRemovesTheToken)
{
    startGame();
    Server_Card *banner = enter(players[0], "Test Banner");
    ASSERT_NE(banner, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    Command_ResolveCard resolve;
    resolve.set_card_id(offer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ges.sendToGame(game);

    const QList<Server_Card *> table = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 2) << "the copy token joins the source";
    Server_Card *token = table.last();
    EXPECT_EQ(token->getCopyMods().addColors, QStringList{"Red"});
    const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_TRUE(facts.colors.contains("Red")) << facts.colors.join(",").toStdString();
    EXPECT_TRUE(facts.isToken);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "undo takes the token back";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().first()->getCopyMods().isEmpty());
}

TEST_F(T8094CopiesTest, TemporaryGainThisAbilityKeepsTheAbilityAndRevertsAtEndOfTurn)
{
    startGame();
    Server_Card *stage = put(players[0], "Test Stage");
    Server_Card *forest = put(players[1], "Test Forest");
    ASSERT_NE(stage, nullptr);
    ASSERT_NE(forest, nullptr);
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = stage;
    if (const rules::CardFace *face = serverrules::printedFaceOf(server.library, stage)) {
        ctx.svars = &face->svars;
    }
    ctx.players = {players[0], players[1], players[2]};
    ctx.targeted = true;
    ctx.targetCard = forest;
    ctx.targetZone = ZoneNames::TABLE;
    ctx.targetController = players[1];
    EffectPlan plan;
    const QString line = QStringLiteral(
        "AB$ Clone | Cost$ 2 T | ValidTgts$ Land | Duration$ UntilEndOfTurn | GainThisAbility$ True");
    ASSERT_EQ(handler->plan(rules::ScriptAbility::parse(line), ctx, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(stage->getCopyOf(), QString("Test Forest"));
    EXPECT_FALSE(stage->getCopyMods().grantedAbility.isEmpty());
    EXPECT_TRUE(stage->isTempCopy());
    ASSERT_EQ(steps.size(), 1);
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(stage->getCopyOf().isEmpty());
    EXPECT_TRUE(stage->getCopyMods().isEmpty());
}

TEST(T8094CopySupport, AddColorsIsReadAndBadColorNamesAreRefused)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Self | AddColors$ Red").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Self | AddColors$ Black & Green").isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ Self | AddColors$ ChosenColor").isEmpty());
    // Clone has no colour exception: AddColors$ is a CopyPermanent key.
    EXPECT_FALSE(reasons("DB$ Clone | Defined$ Self | AddColors$ Red").isEmpty());
}

TEST(T8094CopySupport, AttackingCopiesOfPopulateRememberedAndSelectorCardsArePlanned)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Remembered | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Valid Creature.YouCtrl | TokenAttacking$ True").isEmpty());
    // The forms the handler has no defender for stay manual.
    EXPECT_FALSE(reasons("DB$ CopyPermanent | DefinedName$ Grizzly Bears | TokenAttacking$ True").isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ Self | TokenAttacking$ True | Controller$ Opponent").isEmpty());
}

TEST(T8094CopySupport, TemporaryCloneGainThisAbilityIsRead)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("AB$ Clone | ValidTgts$ Creature | Duration$ UntilEndOfTurn | GainThisAbility$ True").isEmpty());
    EXPECT_TRUE(reasons("AB$ Clone | ValidTgts$ Creature | Duration$ UntilYourNextTurn | GainThisAbility$ True")
                    .isEmpty());
    // A permanent Clone still reads it, and AddSVars$ on an activated line stays manual.
    EXPECT_TRUE(reasons("AB$ Clone | ValidTgts$ Creature | GainThisAbility$ True").isEmpty());
    EXPECT_FALSE(
        reasons("AB$ Clone | ValidTgts$ Creature | GainThisAbility$ True | AddSVars$ Note").isEmpty());
}

} // namespace
