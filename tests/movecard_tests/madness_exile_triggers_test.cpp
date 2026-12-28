/** @file madness_exile_triggers_test.cpp
 *  @brief T2: a spell cast from exile by its madness question raises SpellCast triggers like any other cast.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"cycle", "Name:Test Cycle Madman\nManaCost:2 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\nK:Cycling:1\n"},
    {"pit", "Name:Test Pit\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ Discard<1/Card> | NumCards$ 1\n"},
    // A modal spell with madness: casting it for madness must still offer its modes.
    {"charm", "Name:Test Charm Madman\nManaCost:1 U\nTypes:Sorcery\nK:Madness:U\n"
              "A:SP$ Charm | Choices$ DBDraw,DBGain | CharmNum$ 1\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    // "Whenever you cast a spell, gain 1 life": one offer per cast.
    {"watcher", "Name:Test Cast Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Only a spell cast from exile: the madness cast is one.
    {"exilewatcher", "Name:Test Exile Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card.wasCastFromExile | TriggerZones$ Battlefield | "
                     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // "Whenever you cycle a card, gain 1 life".
    {"cyclewatcher", "Name:Test Cycle Watcher\nManaCost:2\nTypes:Enchantment\n"
                     "T:Mode$ Cycled | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Madman", "Test Cycle Madman", "Test Charm Madman", "Test Pit", "Test Cast Watcher",
                             "Test Exile Watcher", "Test Cycle Watcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MadnessExileTriggersTest : public ::testing::Test
{
protected:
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(const Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to, outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            Server_Card *card = deck->getCards().at(i);
            if (card->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Runs @p command through the ordinary command loop, as a client's command would.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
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

    /// Answers the open prompt with the option at @p option.
    Response::ResponseCode answer(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        return send(players[pending->responderId], command);
    }

    /// The trigger offers sitting on @p player's stack (an activated ability token is not one).
    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Puts @p name in @p player's hand by first moving it there from the library.
    static Server_Card *toHand(Server_Player *player, const QString &name)
    {
        return place(player, name, ZoneNames::HAND);
    }
};

TEST_F(MadnessExileTriggersTest, CastingAMadnessCardOffersSpellCastTriggers)
{
    startGame();
    place(players[0], "Test Cast Watcher", ZoneNames::TABLE);
    Server_Card *madman = toHand(players[0], "Test Madman");
    ASSERT_NE(madman, nullptr);
    const int id = madman->getId();

    // Dragging it to the graveyard is a discard: it is exiled and its owner is asked.
    ASSERT_EQ(moveCmd(players[0], madman, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_TRUE(pending->madness);
    ASSERT_TRUE(offers(players[0]).isEmpty()) << "a discard is not a spell";

    ASSERT_EQ(answer(0), Response::RespOk); // cast it
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(id), nullptr);
    const QList<Server_Card *> castOffers = offers(players[0]);
    ASSERT_EQ(castOffers.size(), 1) << "whenever you cast a spell fires for the madness cast";
    EXPECT_EQ(castOffers[0]->getName(), QStringLiteral("Test Cast Watcher"));
    // The cast is in the turn's history, as one from exile.
    ASSERT_FALSE(game->getTurnHistory()->casts.isEmpty());
    EXPECT_EQ(game->getTurnHistory()->casts.first().casterId, players[0]->getPlayerId());
    EXPECT_EQ(game->getTurnHistory()->casts.first().spell.card.castFromZone, QString(ZoneNames::EXILE));
}

TEST_F(MadnessExileTriggersTest, DecliningTheMadnessQuestionOffersNothing)
{
    startGame();
    place(players[0], "Test Cast Watcher", ZoneNames::TABLE);
    Server_Card *madman = toHand(players[0], "Test Madman");
    ASSERT_NE(madman, nullptr);
    const int id = madman->getId();
    ASSERT_EQ(moveCmd(players[0], madman, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(1), Response::RespOk); // put it into the graveyard
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(game->getTurnHistory()->casts.isEmpty());
}

TEST_F(MadnessExileTriggersTest, ACycledMadnessCardCastOffersSpellCastTriggers)
{
    startGame();
    place(players[0], "Test Cast Watcher", ZoneNames::TABLE);
    Server_Card *card = toHand(players[0], "Test Cycle Madman");
    ASSERT_NE(card, nullptr);
    const int id = card->getId();

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(id);
    cmd->set_zone(ZoneNames::HAND);
    cmd->set_cycle(true);
    cmd->set_pay_cost(false);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->madness);

    ASSERT_EQ(answer(0), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(id), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1) << "whenever you cast a spell fires for the cycled madness cast";
    EXPECT_EQ(offers(players[0])[0]->getName(), QStringLiteral("Test Cast Watcher"));
}

TEST_F(MadnessExileTriggersTest, AMadnessCardDiscardedAsACostCastOffersSpellCastTriggers)
{
    startGame();
    place(players[0], "Test Cast Watcher", ZoneNames::TABLE);
    Server_Card *pit = place(players[0], "Test Pit", ZoneNames::TABLE);
    Server_Card *madman = toHand(players[0], "Test Madman");
    ASSERT_NE(pit, nullptr);
    ASSERT_NE(madman, nullptr);
    const int id = madman->getId();

    // Activate the pit and pay its cost with the madness card.
    Command_ActivateAbility activate;
    activate.set_card_id(pit->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
            token = zone(players[0], ZoneNames::STACK)->getCard(event.GetExtension(Event_GameLogNotice::ext).card_id());
        }
    }
    ASSERT_NE(token, nullptr);
    Command_PayCost pay;
    pay.set_card_id(token->getId());
    GameEventStorage payEvents;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, payEvents), Response::RespOk);
    const PendingResolve *alt = game->getPendingResolve();
    ASSERT_NE(alt, nullptr);
    ASSERT_TRUE(alt->altCostRequest);
    GameEventStorage answerEvents;
    ASSERT_EQ(players[0]->answerAltCostPay(*alt, {QStringLiteral("c%1").arg(id)}, answerEvents), Response::RespOk);
    answerEvents.sendToGame(game);

    // The discard's madness question: casting it is a spell cast.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->madness);
    ASSERT_EQ(answer(0), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(id), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1) << "whenever you cast a spell fires for the madness cast";
    EXPECT_EQ(offers(players[0])[0]->getName(), QStringLiteral("Test Cast Watcher"));
}

TEST_F(MadnessExileTriggersTest, TheOfferedCastTriggerResolvesAndUndoes)
{
    startGame();
    place(players[0], "Test Cast Watcher", ZoneNames::TABLE);
    Server_Card *madman = toHand(players[0], "Test Madman");
    ASSERT_NE(madman, nullptr);
    ASSERT_EQ(moveCmd(players[0], madman, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(answer(0), Response::RespOk);
    const QList<Server_Card *> castOffers = offers(players[0]);
    ASSERT_EQ(castOffers.size(), 1);
    const int life = players[0]->getLifeTotal();

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(castOffers[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(offers(players[0]).size(), 1) << "undo brings the offer back";
}

TEST_F(MadnessExileTriggersTest, ACastFromExileWatcherMatchesTheMadnessCast)
{
    startGame();
    place(players[0], "Test Exile Watcher", ZoneNames::TABLE);
    Server_Card *madman = toHand(players[0], "Test Madman");
    ASSERT_NE(madman, nullptr);
    ASSERT_EQ(moveCmd(players[0], madman, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(answer(0), Response::RespOk);
    const QList<Server_Card *> castOffers = offers(players[0]);
    ASSERT_EQ(castOffers.size(), 1) << "the cast from exile matches Card.wasCastFromExile";
    EXPECT_EQ(castOffers[0]->getName(), QStringLiteral("Test Exile Watcher"));
}

TEST_F(MadnessExileTriggersTest, CastingFromExileByHandOffersSpellCastTriggers)
{
    startGame();
    place(players[0], "Test Exile Watcher", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    // The adventure-style cast: the client moves the card from exile onto the stack.
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::EXILE, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), QStringLiteral("Test Exile Watcher"));
}

TEST_F(MadnessExileTriggersTest, ACycledMadnessCardOffersCycledTriggersToo)
{
    startGame();
    place(players[0], "Test Cycle Watcher", ZoneNames::TABLE);
    place(players[0], "Test Cast Watcher", ZoneNames::TABLE);
    Server_Card *card = toHand(players[0], "Test Cycle Madman");
    ASSERT_NE(card, nullptr);
    const int id = card->getId();

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(id);
    cmd->set_zone(ZoneNames::HAND);
    cmd->set_cycle(true);
    cmd->set_pay_cost(false);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    const auto names = [this]() {
        QSet<QString> found;
        for (const Server_Card *offer : offers(players[0])) {
            found.insert(offer->getName());
        }
        return found;
    };
    EXPECT_TRUE(names().contains(QStringLiteral("Test Cycle Watcher"))) << "the cycle itself triggers";
    EXPECT_FALSE(names().contains(QStringLiteral("Test Cast Watcher"))) << "nothing was cast yet";

    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->madness);
    ASSERT_EQ(answer(0), Response::RespOk);
    EXPECT_TRUE(names().contains(QStringLiteral("Test Cycle Watcher")));
    EXPECT_TRUE(names().contains(QStringLiteral("Test Cast Watcher"))) << "the madness cast triggers";
}

TEST_F(MadnessExileTriggersTest, AMadnessSpellChoosesItsModesWhenCast)
{
    startGame();
    Server_Card *charm = toHand(players[0], "Test Charm Madman");
    ASSERT_NE(charm, nullptr);
    const int id = charm->getId();
    ASSERT_EQ(moveCmd(players[0], charm, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->madness);
    ASSERT_EQ(answer(0), Response::RespOk);
    // noteCastForChoice ran for the cast: the modes are asked now, as for a cast from hand.
    const PendingResolve *modes = game->getPendingResolve();
    ASSERT_NE(modes, nullptr);
    EXPECT_EQ(modes->cardId, id);
    EXPECT_EQ(modes->castChoice, PendingResolve::CastModes);
}

} // namespace
