// t8-764: a trigger Cost$ `ExiledMoveToGrave<N/Card.ExiledWithSource/...>` moves the cards this source exiled from
// exile into their owners' graveyards. Scripts are made-up cards.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigX | TriggerDescription$ x\n";

QStringList costReasons(const QString &cost)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(kEnters) + QStringLiteral("SVar:TrigX:AB$ Draw | NumCards$ 1 | Cost$ ") +
                         cost + QLatin1Char('\n');
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

UnlessSpec specOf(const QString &cost)
{
    const ScriptAbility link =
        UnlessSpec::fromTriggerCost(ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ ") + cost));
    return UnlessSpec::parse(link, nullptr);
}
} // namespace

TEST(T8CostExiledWithSourceGraveyard, ExiledWithSourcePicksTheSourcesExiledCards)
{
    const QString cost = QStringLiteral("ExiledMoveToGrave<1/Card.ExiledWithSource/card exiled with CARDNAME>");
    const UnlessSpec spec = specOf(cost);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Exile"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Card.ExiledWithSource"));
    EXPECT_TRUE(costReasons(cost).isEmpty()) << costReasons(cost).join(",").toStdString();
}

TEST(T8CostExiledWithSourceGraveyard, OtherSelectorsStayRefused)
{
    EXPECT_FALSE(specOf(QStringLiteral("ExiledMoveToGrave<1/Card.YouOwn/card>")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("ExiledMoveToGrave<1/Card.ExiledWithSource+YouOwn/card>")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("ExiledMoveToGrave<X/Card.ExiledWithSource/card>")).isSupported());
}

TEST(T8CostExiledWithSourceGraveyard, TheCostIsMandatoryAndNamesNoOpponent)
{
    // "Put a card exiled with it into its owner's graveyard. If you do, ...": not a choice (Foreboding Steamboat).
    const UnlessSpec spec = specOf(QStringLiteral("ExiledMoveToGrave<1/Card.ExiledWithSource/card exiled with CARDNAME>"));
    ASSERT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.mandatory);
    const QString text = spec.partText();
    EXPECT_FALSE(text.contains(QStringLiteral("opponent"))) << text.toStdString();
    EXPECT_TRUE(specOf(QStringLiteral("ExiledMoveToGrave<1/Card.OppOwn/card an opponent owns>"))
                    .partText()
                    .contains(QStringLiteral("opponent")));
}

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

// Exiles a card of the controller's hand when they draw (recorded as exiled with it); when an opponent draws, the
// cost puts one of those cards into its owner's graveyard, then the controller gains 3 and 2 life.
const char *kScripts[][2] = {
    {"hoard", "Name:Test Hoarder\nManaCost:3 B\nTypes:Artifact\n"
              "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigExile\n"
              "SVar:TrigExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
              "Hidden$ True | Mandatory$ True\n"
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigPay\n"
              "SVar:TrigPay:AB$ GainLife | Cost$ ExiledMoveToGrave<1/Card.ExiledWithSource/card exiled with CARDNAME> | "
              "LifeAmount$ 3 | SubAbility$ DBMore\n"
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hoarder", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}
} // namespace

class CostExiledWithSourceTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode drawCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(1);
        return send(player, command);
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

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QString gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out.join(QStringLiteral("; "));
    }

    /// Resolves the one offer of player 0 and answers every question with its first option.
    void resolveOffer()
    {
        ASSERT_EQ(offers(players[0]).size(), 1);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offers(players[0])[0]->getId());
        ASSERT_EQ(send(players[0], command), Response::RespOk) << gaps().toStdString();
        for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
            const PendingResolve *pending = game->getPendingResolve();
            Command_PromptResponse response;
            response.set_prompt_id(pending->promptId);
            response.add_option(0);
            auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
            GameEventStorage ges;
            ResponseContainer rc(0);
            ASSERT_EQ(responder->cmdPromptResponse(response, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
    }

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    }

    static int count(Server_Player *p, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : zone(p, zoneName)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(0)->getCount();
    }

    /// The source exiles a card from the hand (recorded), then an opponent draws: the pay offer is player 0's.
    void exileThenOpponentDraws()
    {
        place(players[0], QStringLiteral("Test Hoarder"), ZoneNames::TABLE);
        ASSERT_EQ(drawCmd(players[0]), Response::RespOk);
        resolveOffer();
        ASSERT_EQ(drawCmd(players[1]), Response::RespOk);
    }
};

TEST_F(CostExiledWithSourceTest, PutsTheSourcesExiledCardIntoItsGraveyardAndUndoesAsOne)
{
    startGame();
    const Server_Card *other = place(players[0], QStringLiteral("Test Bear"), ZoneNames::EXILE); // not exiled by it
    ASSERT_NE(other, nullptr);
    const int exile = zone(players[0], ZoneNames::EXILE)->getCards().size();
    const int life = lifeOf(players[0]);
    exileThenOpponentDraws();
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exile + 1) << "the source exiled a card";
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    resolveOffer();
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exile) << "the recorded card left exile";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1) << "the unrelated card stays";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave + 1) << "into its owner's graveyard";
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exile + 1) << "cost and effect undo as one";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(CostExiledWithSourceTest, NothingExiledWithTheSourceMeansNothingToPay)
{
    startGame();
    place(players[0], QStringLiteral("Test Hoarder"), ZoneNames::TABLE);
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::EXILE); // exiled, but not by the source
    ASSERT_EQ(drawCmd(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    const int exile = zone(players[0], ZoneNames::EXILE)->getCards().size();
    resolveOffer();
    EXPECT_EQ(lifeOf(players[0]), life) << "unpayable: neither the link nor its SubAbility runs";
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exile);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
}
