/** @file t8_kw_stickersheet_p2_test.cpp
 *  @brief STICKERSHEET p2: the PutSticker effect is supported on its source, sticker sheet cards are no longer
 *  reported as gaps, and the handler pays the ticket cost and puts the chosen sticker on the permanent.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *const SHEET = "Name:Test Sheet\nManaCost:no cost\nTypes:Stickers\n"
                          "K:StickerSheet:STK1,STK2,STK3\n"
                          "SVar:STK1:Kind$ Name | Word$ Hot Dog\n"
                          "SVar:STK2:Kind$ Ability | Tickets$ 3 | Text$ Flying | Keywords$ Flying\n"
                          "SVar:STK3:Kind$ PT | Tickets$ 2 | Power$ 1 | Toughness$ 4\n";

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    for (const auto &k : s.keywordLines) {
        out += k.reasons;
    }
    return out;
}

QString putter(const QString &params)
{
    return QStringLiteral("Name:T\nManaCost:1\nTypes:Creature Guest\nPT:1/1\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ TrigSticker\nSVar:TrigSticker:DB$ PutSticker | ") +
           params + QLatin1Char('\n');
}
} // namespace

TEST(StickerSheetPut, AStickerSheetCardIsNoLongerAGap)
{
    const QStringList r = reasonsOf(QString::fromLatin1(SHEET));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(StickerSheetPut, ABrokenSheetStillReportsTheShape)
{
    const QStringList r = reasonsOf(QStringLiteral("Name:X\nManaCost:no cost\nTypes:Stickers\nK:StickerSheet:STK1\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("keyword:StickerSheet.shape")));
}

TEST(StickerSheetPut, PutStickerOnSelfIsSupported)
{
    for (const char *params : {"Defined$ Self", "Defined$ Self | Kind$ Name | Optional$ True"}) {
        const QStringList r = reasonsOf(putter(QString::fromLatin1(params)));
        if (!r.isEmpty()) {
            std::cerr << "error: REASONS " << r.join(QLatin1Char(',')).toStdString() << std::endl;
        }
        EXPECT_TRUE(r.isEmpty()) << params;
    }
}

TEST(StickerSheetPut, OtherFormsStayManual)
{
    EXPECT_FALSE(reasonsOf(putter(QStringLiteral("Choices$ Permanent.nonLand+YouOwn | Optional$ True"))).isEmpty());
    EXPECT_FALSE(reasonsOf(putter(QStringLiteral("Defined$ Self | Kind$ Hologram"))).isEmpty());
}

TEST(StickerSheetPut, TheHandlerIsRegistered)
{
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("PutSticker")), nullptr);
}

namespace
{
class FixedRng : public RNG_Abstract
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

class StickerPutTest : public ::testing::Test
{
protected:
    FixedRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    int ticketId = -1;

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("sheet", SHEET);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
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

    void startGame(int tickets)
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
            DeckList deck;
            deck.addCard("Test Sheet", "main");
            for (int n = 0; n < 30; ++n) {
                deck.addCard("Test Bear", "main");
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);

        Command_CreateCounter counter;
        counter.set_counter_name("ticket");
        counter.mutable_counter_color()->set_r(1);
        counter.mutable_counter_color()->set_g(2);
        counter.mutable_counter_color()->set_b(3);
        counter.set_radius(20);
        counter.set_value(tickets);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateCounter(counter, rc, ges), Response::RespOk);
        for (auto it = players[0]->getCounters().constBegin(); it != players[0]->getCounters().constEnd(); ++it) {
            ticketId = it.key();
        }
        ASSERT_GE(ticketId, 0);
    }

    int tickets() const
    {
        return players[0]->getCounters().value(ticketId)->getCount();
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Plans the link as a chain would: earlier effects' tickets and chosen stickers are visible to later links.
    struct Chain
    {
        QMap<QString, QString> svars;
        EffectPlan plan;
        QStringList lastOffered;
        QString pick; ///< option key suffix (the sticker SVar) to choose; empty: the first option
    };

    QString planLink(Chain &chain, Server_Card *target, const QString &params, const QString &pick)
    {
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("PutSticker"));
        EXPECT_NE(handler, nullptr);
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[0];
        ctx.library = &server.library;
        ctx.sourcePermanent = target;
        ctx.svars = &chain.svars;
        ctx.setSVar = [&chain](const QString &name, const QString &value) { chain.svars.insert(name, value); };
        ctx.plannedPlayerCounters = [&chain](const Server_Player *player, const QString &kind) {
            int total = 0;
            for (const auto &effect : chain.plan.effects) {
                total += effect->plannedPlayerCounter(player, kind);
            }
            return total;
        };
        ctx.ask = [&chain, &pick](const PromptSpec &spec, QStringList &keys) {
            chain.lastOffered.clear();
            for (const PromptOption &option : spec.options) {
                chain.lastOffered.append(option.key);
                if (!pick.isEmpty() && option.key.endsWith(QLatin1Char(':') + pick)) {
                    keys = {option.key};
                }
            }
            if (keys.isEmpty()) {
                keys = {spec.options.value(0).key};
            }
            return true;
        };
        chain.lastOffered.clear();
        return handler->plan(rules::ScriptAbility::parse(QStringLiteral("DB$ PutSticker | ") + params), ctx,
                             chain.plan);
    }
};
} // namespace

TEST_F(StickerPutTest, ResolveAndUndoFindTheSheetInTheSideboard)
{
    startGame(5);
    Server_Card *sheet = put(players[0], QStringLiteral("Test Sheet"), ZoneNames::SIDEBOARD);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(sheet, nullptr);
    ASSERT_NE(bear, nullptr);
    bear->setOwnerPlayerId(players[0]->getPlayerId());

    Chain chain;
    ASSERT_TRUE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QStringLiteral("STK2")).isEmpty());
    ASSERT_EQ(chain.plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    chain.plan.effects[0]->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(tickets(), 2);
    EXPECT_EQ(bear->getStickers().size(), 1);
    EXPECT_TRUE(sheet->getStickers().contains(QStringLiteral("STK2")));

    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("PutSticker"));
    EXPECT_TRUE(handler->checkUndo(game, steps[0]).isEmpty());
    GameEventStorage undoGes;
    handler->undo(game, steps[0], undoGes);
    EXPECT_TRUE(bear->getStickers().isEmpty());
    EXPECT_FALSE(sheet->getStickers().contains(QStringLiteral("STK2")));
    EXPECT_EQ(tickets(), 5);
}

/// #4247: a bounce clears the sticker; undoing the bounce puts it back, and the older PutSticker undo still works.
TEST_F(StickerPutTest, BounceUndoRestoresTheStickerAndPutStickerStillUndoes)
{
    startGame(5);
    ASSERT_NE(put(players[0], QStringLiteral("Test Sheet"), ZoneNames::SIDEBOARD), nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setOwnerPlayerId(players[0]->getPlayerId());

    Chain chain;
    ASSERT_TRUE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QStringLiteral("STK1")).isEmpty());
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    chain.plan.effects[0]->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);
    ASSERT_EQ(bear->getStickers().size(), 1);

    GameCommand bounce;
    auto *move = bounce.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(0);
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
    move->set_target_player_id(0);
    move->set_target_zone(ZoneNames::HAND);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage bounceGes;
    ASSERT_EQ(players[0]->processGameCommand(bounce, rc, bounceGes), Response::RespOk);
    EXPECT_TRUE(bear->getStickers().isEmpty());
    ASSERT_EQ(bear->getZone()->getName(), QString::fromLatin1(ZoneNames::HAND));

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString::fromLatin1(ZoneNames::TABLE));
    ASSERT_EQ(bear->getStickers().size(), 1);
    EXPECT_EQ(bear->getStickers().first(), QStringLiteral("Name:Hot Dog"));

    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("PutSticker"));
    EXPECT_TRUE(handler->checkUndo(game, steps[0]).isEmpty());
    GameEventStorage putUndoGes;
    handler->undo(game, steps[0], putUndoGes);
    EXPECT_TRUE(bear->getStickers().isEmpty());
}

TEST_F(StickerPutTest, ARuleBreakingOwnerIsRefused)
{
    startGame(5);
    ASSERT_NE(put(players[0], QStringLiteral("Test Sheet"), ZoneNames::SIDEBOARD), nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setOwnerPlayerId(players[1]->getPlayerId()); // stolen: players[0] controls it but does not own it

    Chain chain;
    EXPECT_FALSE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QString()).isEmpty());
    EXPECT_TRUE(chain.plan.effects.isEmpty());
}

TEST_F(StickerPutTest, ChainedLinksDoNotReofferOrOverspend)
{
    startGame(4);
    ASSERT_NE(put(players[0], QStringLiteral("Test Sheet"), ZoneNames::SIDEBOARD), nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setOwnerPlayerId(players[0]->getPlayerId());

    Chain chain;
    ASSERT_TRUE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QStringLiteral("STK2")).isEmpty());
    EXPECT_EQ(chain.lastOffered.size(), 3);
    // 4 tickets, 3 already planned: the 2-ticket sticker is out of reach and STK2 is spent.
    ASSERT_TRUE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QString()).isEmpty());
    ASSERT_EQ(chain.lastOffered.size(), 1);
    EXPECT_TRUE(chain.lastOffered[0].endsWith(QStringLiteral(":STK1")));
    // Name sticker planned too: nothing left to offer, so nothing more is planned.
    const int planned = chain.plan.effects.size();
    ASSERT_TRUE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QString()).isEmpty());
    EXPECT_TRUE(chain.lastOffered.isEmpty());
    EXPECT_EQ(chain.plan.effects.size(), planned);
}

TEST_F(StickerPutTest, APermanentThatLeftTheBattlefieldIsRefused)
{
    startGame(5);
    ASSERT_NE(put(players[0], QStringLiteral("Test Sheet"), ZoneNames::SIDEBOARD), nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    bear->setOwnerPlayerId(players[0]->getPlayerId());

    Chain chain;
    EXPECT_FALSE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QString()).isEmpty());
    EXPECT_TRUE(chain.plan.effects.isEmpty());
}

TEST_F(StickerPutTest, UndoFindsAStolenPermanentInItsControllersZone)
{
    startGame(5);
    ASSERT_NE(put(players[0], QStringLiteral("Test Sheet"), ZoneNames::SIDEBOARD), nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setOwnerPlayerId(players[0]->getPlayerId());

    Chain chain;
    ASSERT_TRUE(planLink(chain, bear, QStringLiteral("Defined$ Self"), QStringLiteral("STK1")).isEmpty());
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    chain.plan.effects[0]->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);
    // The step names the zone holder (the controller), not a changed owner field.
    bear->setOwnerPlayerId(players[1]->getPlayerId());
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("PutSticker"));
    EXPECT_TRUE(handler->checkUndo(game, steps[0]).isEmpty());
    GameEventStorage undoGes;
    handler->undo(game, steps[0], undoGes);
    EXPECT_TRUE(bear->getStickers().isEmpty());
}
