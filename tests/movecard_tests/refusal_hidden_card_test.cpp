/** @file refusal_hidden_card_test.cpp
 *  @brief A refusal names a hidden card (in a hand or a library, or face down) only to the player who acted.
 *         Every player's own notices are checked, and a spectator's. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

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
                notices.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    QList<Event_GameLogNotice> notices; ///< what this player was really sent
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cycler", "Name:Test Cycler\nManaCost:4 G\nTypes:Creature Beast\nPT:4/4\nK:Cycling:2\n"},
    // Neither ability can be activated: nobody controls a Dragon.
    {"channel",
     "Name:Test Channel\nManaCost:3 G\nTypes:Creature Spirit\nPT:3/3\nA:AB$ Draw | Cost$ 2 G Discard<1/CARDNAME> "
     "| ActivationZone$ Hand | IsPresent$ Dragon.YouCtrl | NumCards$ 1\n"},
    {"morph", "Name:Test Morph\nManaCost:4 G\nTypes:Creature Beast\nPT:5/5\nK:Morph:3 G\n"},
    {"tapper",
     "Name:Test Tapper\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ 3 | IsPresent$ Dragon.YouCtrl | NumCards$ 1\n"},
    {"drum", "Name:Test Drum\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T tapXType<1/Creature> | Produced$ G\n"},
    // A line the server can't run: the spell is resolved by hand.
    {"unknown", "Name:Test Unknown\nManaCost:2 G\nTypes:Sorcery\nA:SP$ NoSuchEffect | NumCards$ 1\n"},
    {"sneak",
     "Name:Test Sneak\nManaCost:2 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield "
     "| ChangeType$ Creature.YouOwn | ChangeNum$ 1\n"},
};

std::string makeDeck(int player)
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Cycler", "Test Channel", "Test Morph", "Test Tapper", "Test Sneak", "Test Unknown", "Test Drum"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Unscripted", "main"); // no script: the server can't tell what it is
    if (player == 1) {
        deck.addCard("Test Secret", "main"); // only player 1 has one
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RefusalHiddenCardTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    ServerInfo_User watcherInfo;
    QuietUserInterface *watcher = nullptr; ///< a spectator
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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
        delete watcher;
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
                          .spectatorsAllowed = true,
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
            cmd.set_deck(makeDeck(i));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        watcherInfo.set_name("W");
        watcherInfo.set_user_level(ServerInfo_User::IsRegistered);
        watcher = new QuietUserInterface(&server, watcherInfo);
        game->addPlayer(watcher, rc, GameRoleInfo{.isSpectator = true}, false);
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
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Starts a fresh turn (the opening hand counts as cards drawn in the first one), puts @p name on top of
    /// player 0's library and draws one card.
    Server_Card *drawOnTopOfLibrary(const QString &name, int count = 1)
    {
        game->turn().nextTurn();
        Server_Card *card = onTop(name);
        draw(count);
        return card;
    }

    /// Moves @p name (through the hand) to the top of player 0's library.
    Server_Card *onTop(const QString &name)
    {
        if (!find(players[0], ZoneNames::HAND, name)) {
            put(players[0], name, ZoneNames::HAND);
        }
        Server_Card *card = put(players[0], name, ZoneNames::DECK);
        EXPECT_NE(card, nullptr);
        EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), card);
        return card;
    }

    void draw(int count)
    {
        Command_DrawCards cmd;
        cmd.set_number(count);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The same draw, keeping the events so a test can read what the others were sent.
    void drawEvents(int count, GameEventStorage &ges)
    {
        Command_DrawCards cmd;
        cmd.set_number(count);
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The prompt sent to everyone but the responder.
    static Event_PromptRequest othersPrompt(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    Response::ResponseCode answer(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending ? pending->promptId : 0);
        cmd.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = players[0]->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    QString previewCost(Server_Card *spell)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? QString::fromStdString(re->cost()) : QStringLiteral("<no response>");
    }

    static Server_Card *find(Server_Player *player, const char *z, const QString &name)
    {
        for (Server_Card *c : zone(player, z)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }
};

const QString kNeutral = QStringLiteral("the reason is about a card you can't see");

class RefusalTest : public RefusalHiddenCardTest
{
protected:
    template <typename Command> Response::ResponseCode send(const Command &cmd)
    {
        for (auto *ui : {uis[0], uis[1], uis[2], watcher}) {
            ui->notices.clear();
        }
        GameCommand wrapped;
        wrapped.MutableExtension(Command::ext)->CopyFrom(cmd);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto response = players[0]->processGameCommand(wrapped, rc, ges);
        ges.sendToGame(game); // as the protocol handler does, whatever the response is
        return response;
    }

    Response::ResponseCode resolveSpell(const Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        return send(cmd);
    }

    Response::ResponseCode activate(const Server_Card *card, const char *from, bool cycle = false)
    {
        Command_ActivateAbility cmd;
        cmd.set_zone(from);
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        if (cycle) {
            cmd.set_cycle(true);
        }
        return send(cmd);
    }

    /// The actor's one notice names @p name; the others' has @p othersName and the neutral reason, and never @p name.
    void expectHidden(const std::string &name, const std::string &othersName)
    {
        ASSERT_EQ(uis[0]->notices.size(), 1);
        const Event_GameLogNotice &own = uis[0]->notices.first();
        EXPECT_NE((own.card_name() + own.reason()).find(name), std::string::npos) << own.ShortDebugString();
        EXPECT_NE(own.reason(), kNeutral.toStdString());
        for (const auto *ui : {uis[1], uis[2], watcher}) {
            ASSERT_EQ(ui->notices.size(), 1);
            const Event_GameLogNotice &seen = ui->notices.first();
            EXPECT_EQ(seen.card_name(), othersName);
            EXPECT_EQ(seen.reason(), kNeutral.toStdString());
            EXPECT_EQ(seen.notice_type(), own.notice_type());
        }
    }

    /// Nobody, the actor included, reads the reason: the card it names is one they may not see.
    void expectWithheld(const std::string &cardName)
    {
        for (const auto *ui : {uis[0], uis[1], uis[2], watcher}) {
            ASSERT_EQ(ui->notices.size(), 1);
            EXPECT_EQ(ui->notices.first().card_name(), cardName);
            EXPECT_EQ(ui->notices.first().reason(), kNeutral.toStdString());
        }
    }

    /// Everyone gets the same notice, and it names @p name.
    void expectPublic(const std::string &name)
    {
        ASSERT_EQ(uis[0]->notices.size(), 1);
        const std::string own = uis[0]->notices.first().ShortDebugString();
        EXPECT_NE(own.find(name), std::string::npos) << own;
        for (const auto *ui : {uis[1], uis[2], watcher}) {
            ASSERT_EQ(ui->notices.size(), 1);
            EXPECT_EQ(ui->notices.first().ShortDebugString(), own);
        }
    }
};

TEST_F(RefusalTest, AnUnpaidCyclingNamesTheHandCardOnlyToItsOwner)
{
    startGame();
    const Server_Card *card = put(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    EXPECT_NE(activate(card, ZoneNames::HAND, true), Response::RespOk);
    expectHidden("Test Cycler", "a card");
    EXPECT_EQ(uis[0]->notices.first().card_id(), card->getId());
    EXPECT_EQ(uis[1]->notices.first().card_id(), -1);
}

TEST_F(RefusalTest, ACardWithoutCyclingIsNamedOnlyToItsOwner)
{
    startGame();
    const Server_Card *card = put(players[0], "Test Channel", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    EXPECT_NE(activate(card, ZoneNames::HAND, true), Response::RespOk);
    expectHidden("Test Channel", "a card");
}

TEST_F(RefusalTest, AnAbilityRefusedInTheHandNamesTheCardOnlyToItsOwner)
{
    startGame();
    const Server_Card *card = put(players[0], "Test Channel", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    EXPECT_NE(activate(card, ZoneNames::HAND), Response::RespOk);
    expectHidden("Test Channel", "a card");
}

// A static that shows the hand to everyone: the card is no secret.
TEST_F(RefusalTest, ARevealedHandCardStaysNamed)
{
    startGame();
    const Server_Card *card = put(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    card->getZone()->staticRevealedCardIds().insert(card->getId());
    EXPECT_NE(activate(card, ZoneNames::HAND, true), Response::RespOk);
    expectPublic("Test Cycler");
}

TEST_F(RefusalTest, APermanentStaysNamedThoughOthersHaveOneInTheLibrary)
{
    startGame();
    const Server_Card *card = put(players[0], "Test Tapper");
    ASSERT_NE(card, nullptr);
    EXPECT_NE(activate(card, ZoneNames::TABLE), Response::RespOk);
    expectPublic("Test Tapper");
}

TEST_F(RefusalTest, AFaceDownPermanentIsNamedToNobodyElseWhenItsCostIsNotPaid)
{
    startGame();
    Server_Card *card = put(players[0], "Test Morph");
    ASSERT_NE(card, nullptr);
    card->setFaceDown(true);
    Command_FlipCard cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(card->getId());
    cmd.set_face_down(false);
    cmd.set_pay_cost(true);
    EXPECT_NE(send(cmd), Response::RespOk);
    ASSERT_EQ(uis[1]->notices.size(), 1);
    EXPECT_EQ(uis[1]->notices.first().card_name(), "");
    EXPECT_EQ(uis[1]->notices.first().reason(), kNeutral.toStdString()); // the reason would give the morph cost away
    EXPECT_EQ(uis[1]->notices.first().card_id(), card->getId());
    EXPECT_NE(uis[0]->notices.first().reason(), kNeutral.toStdString());
}

TEST_F(RefusalTest, AResolveRefusedOverAHandCardNamesItOnlyToTheCaster)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Unscripted", ZoneNames::HAND), nullptr);
    const Server_Card *spell = put(players[0], "Test Sneak", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_NE(resolveSpell(spell), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    expectHidden("Test Unscripted", "Test Sneak");
}

// Another copy lies in the open: the reason may still mean the one in the hand.
TEST_F(RefusalTest, AHandCardStaysHiddenWhenAPublicCardHasItsName)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Unscripted", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Test Unscripted", ZoneNames::HAND), nullptr);
    const Server_Card *spell = put(players[0], "Test Sneak", ZoneNames::STACK);
    EXPECT_NE(resolveSpell(spell), Response::RespOk);
    expectHidden("Test Unscripted", "Test Sneak");
}

class RefusedResolve : public RefusalTest
{
protected:
    /// Player 0's resolve is refused with a reason that names @p name.
    void refuseOver(const char *name, const char *spell = "Spell")
    {
        for (auto *ui : {uis[0], uis[1], uis[2], watcher}) {
            ui->notices.clear();
        }
        Event_GameLogNotice notice;
        notice.set_card_name(spell);
        notice.set_reason(std::string("can't read ") + name);
        GameEventStorage ges;
        game->enqueueRefusal(notice, players[0]->getPlayerId(), nullptr, ges, Server_Game::RefusalAbout::Resolve);
        ges.sendToGame(game);
    }
};

TEST_F(RefusedResolve, ALibraryCardIsNamedOnlyToTheActorUntilOneIsPublic)
{
    startGame();
    for (auto *player : players) { // from hand to the top of the library, if it was drawn
        ASSERT_NE(put(player, "Test Tapper", ZoneNames::HAND), nullptr);
        ASSERT_NE(put(player, "Test Tapper", ZoneNames::DECK), nullptr);
    }
    refuseOver("Test Tapper");
    expectHidden("Test Tapper", "Spell");
    ASSERT_NE(put(players[1], "Test Tapper"), nullptr);
    refuseOver("Test Tapper");
    expectPublic("Test Tapper");
}

TEST_F(RefusedResolve, ACardOnlyAnotherPlayerHasIsNotNamedToTheActor)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Secret", ZoneNames::HAND), nullptr);
    refuseOver("Test Secret");
    for (const auto *ui : {uis[0], uis[1], uis[2], watcher}) {
        ASSERT_EQ(ui->notices.size(), 1);
        EXPECT_EQ(ui->notices.first().card_name(), "Spell");
        EXPECT_EQ(ui->notices.first().reason(), kNeutral.toStdString());
    }
}

// The server can't run this spell, so it is resolved by hand in the open: everyone is told which one and why.
TEST_F(RefusedResolve, ASpellTheServerCantResolveStaysNamedToEveryone)
{
    startGame();
    const Server_Card *spell = put(players[0], "Test Unknown", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_NE(resolveSpell(spell), Response::RespOk);
    expectPublic("Test Unknown");
}

TEST_F(RefusedResolve, AReasonThatNamesTheResolvingSpellIsPublicThoughOneIsInAHand)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Sneak", ZoneNames::STACK), nullptr);
    ASSERT_NE(put(players[0], "Test Sneak", ZoneNames::HAND), nullptr);
    refuseOver("Test Sneak", "Test Sneak");
    expectPublic("Test Sneak");
    EXPECT_EQ(uis[1]->notices.first().reason(), "can't read Test Sneak");
}

// The drum tapped a face-down creature; it was untapped by hand, so the mana can't be undone.
// CR 708.5: the actor may look at their own face-down permanent, so they still read its name.
TEST_F(RefusalTest, AnUndoneManaNamesTheFaceDownCreatureItTappedOnlyToTheActor)
{
    startGame();
    Server_Card *hidden = put(players[0], "Test Morph");
    const Server_Card *drum = put(players[0], "Test Drum");
    ASSERT_NE(hidden, nullptr);
    ASSERT_NE(drum, nullptr);
    hidden->setFaceDown(true);
    Command_TapForMana tap;
    tap.set_card_id(drum->getId());
    tap.set_sacrifice_card_id(hidden->getId()); // the pick for the cost
    ASSERT_EQ(send(tap), Response::RespOk);
    ASSERT_TRUE(hidden->getTapped());
    hidden->setTapped(false);
    EXPECT_NE(send(Command_UndoMana()), Response::RespOk);
    expectHidden("Test Morph", "Test Drum");
}

// A face-down card in the actor's exile without permission to look stays hidden even from the actor.
TEST_F(RefusedResolve, AFaceDownCardInTheActorsExileWithoutLookPermissionIsWithheld)
{
    startGame();
    Server_Card *card = put(players[0], "Test Morph", ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    card->setFaceDown(true);
    refuseOver("Test Morph");
    expectWithheld("Spell");
}

// Once the actor may look at that face-down exiled card, the reason is kept for them and hidden from everyone else.
TEST_F(RefusedResolve, AFaceDownCardInTheActorsExileWithLookPermissionIsKeptForTheActor)
{
    startGame();
    Server_Card *card = put(players[0], "Test Morph", ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    card->setFaceDown(true);
    card->addMayLookFaceDown(players[0]->getPlayerId());
    refuseOver("Test Morph");
    expectHidden("Test Morph", "Spell");
}

// A land type is a card name too. The actor keeps the reason even if only another player has that land.
TEST_F(RefusedResolve, AReasonWithALandTypeIsKeptForTheActor)
{
    startGame();
    ASSERT_NE(put(players[1], "Forest", ZoneNames::HAND), nullptr);
    refuseOver("Forest");
    expectHidden("Forest", "Spell");
}

// The printing says which card it is as well as the name does.
TEST_F(RefusalTest, AFaceDownPermanentsPrintingIsSentToNobodyWhoMayNotLookAtIt)
{
    startGame();
    Server_Card *card = put(players[0], "Test Morph");
    ASSERT_NE(card, nullptr);
    card->setProviderId("prov-morph");
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    const auto seenBy = [&](Server_AbstractParticipant *viewer) {
        ServerInfo_Zone info;
        table->getInfo(&info, viewer, false); // what a game state carries
        EXPECT_EQ(info.card_list_size(), 1);
        return info.card_list_size() == 1 ? info.card_list(0) : ServerInfo_Card();
    };
    const auto dumpedFor = [&](Server_Player *viewer) {
        Command_DumpZone cmd;
        cmd.set_player_id(players[0]->getPlayerId());
        cmd.set_zone_name(ZoneNames::TABLE);
        cmd.set_number_cards(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(viewer->cmdDumpZone(cmd, rc, ges), Response::RespOk);
        const auto *dump = dynamic_cast<Response_DumpZone *>(rc.getResponseExtension());
        EXPECT_TRUE(dump && dump->zone_info().card_list_size() == 1);
        return dump && dump->zone_info().card_list_size() == 1 ? dump->zone_info().card_list(0) : ServerInfo_Card();
    };

    EXPECT_EQ(seenBy(players[1]).provider_id(), "prov-morph"); // face up: public
    EXPECT_EQ(dumpedFor(players[1]).provider_id(), "prov-morph");

    card->setFaceDown(true);
    for (Server_AbstractParticipant *viewer :
         {static_cast<Server_AbstractParticipant *>(players[1]), static_cast<Server_AbstractParticipant *>(nullptr)}) {
        const ServerInfo_Card info = seenBy(viewer);
        EXPECT_TRUE(info.face_down());
        EXPECT_EQ(info.name(), "");
        EXPECT_EQ(info.provider_id(), "");
    }
    EXPECT_EQ(dumpedFor(players[1]).name(), "");
    EXPECT_EQ(dumpedFor(players[1]).provider_id(), "");

    card->addMayLookFaceDown(players[2]->getPlayerId());
    EXPECT_EQ(seenBy(players[2]).name(), "Test Morph");
    EXPECT_EQ(seenBy(players[2]).provider_id(), "prov-morph");
    EXPECT_EQ(seenBy(players[1]).provider_id(), "");
}

} // namespace
