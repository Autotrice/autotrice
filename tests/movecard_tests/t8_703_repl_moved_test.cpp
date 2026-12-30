/** @file t8_703_repl_moved_test.cpp
 *  @brief `R:Event$ Moved` bodies: a coin flip that picks the form (Molten Sentry), a revealed discard that goes
 *         to the library (Nephalia Academy) and a sacrifice as the permanent enters (Sheltered Valley). The real
 *         Forge scripts are used; the tests are skipped without FORGE_CARDSFOLDER.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

namespace
{

/// Every random number is the lowest one plus @c face (a coin: 0 heads, 1 tails).
class FaceRng : public RNG_Abstract
{
public:
    int face = 0;
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(qMin(min + face, max));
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

QString realScriptText(const char *file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + QString::fromLatin1(file));
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString vetoesOf(const char *file)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(realScriptText(file)).faces[0]);
    QStringList out = support.vetoReasons;
    for (const auto &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out.join(QLatin1Char(','));
}

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"duress", "Name:Test Mind Rot\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ Discard | ValidTgts$ Player | NumCards$ 1 | Mode$ TgtChoose\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Molten Sentry", "Nephalia Academy", "Sheltered Valley", "Sheltered Valley",
                             "Test Mind Rot", "Test Mind Rot"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplMovedTest : public ::testing::Test
{
protected:
    FaceRng testRng;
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
        testRng.face = 0;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const std::pair<const char *, const char *> real[] = {{"molten_sentry", "m/molten_sentry.txt"},
                                                              {"nephalia_academy", "n/nephalia_academy.txt"},
                                                              {"sheltered_valley", "s/sheltered_valley.txt"}};
        for (const auto &[path, file] : real) {
            const QString text = realScriptText(file);
            if (text.isEmpty()) {
                GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
            }
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    static Server_Card *named(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Takes a card called @p name from hand or library into the hand.
    Server_Card *inHand(Server_Player *player, const QString &name)
    {
        if (Server_Card *held = named(player, ZoneNames::HAND, name)) {
            return held;
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                           zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                return named(player, ZoneNames::HAND, name);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Casts @p name (hand to stack) and resolves it.
    Server_Card *castAndResolve(Server_Player *player, const QString &name, const char *toZone = ZoneNames::TABLE)
    {
        Server_Card *held = inHand(player, name);
        if (!held) {
            return nullptr;
        }
        Server_Card *spell = move(player, held, ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        EXPECT_EQ(resolveCmd(player, spell), Response::RespOk);
        return named(player, toZone, name);
    }

    /// @p caster casts Mind Rot at @p victim and resolves it.
    Server_Card *mindRot(Server_Player *caster, Server_Player *victim)
    {
        Server_Card *held = inHand(caster, "Test Mind Rot");
        Server_Card *spell = held ? move(caster, held, ZoneNames::STACK) : nullptr;
        if (!spell) {
            return nullptr;
        }
        GameCommand arrow;
        auto *cmd = arrow.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(caster->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(victim->getPlayerId());
        EXPECT_EQ(send(caster, arrow), Response::RespOk);
        EXPECT_EQ(resolveCmd(caster, spell), Response::RespOk);
        return spell;
    }

    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        if (faceDown) {
            cmd->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE, faceDown);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

} // namespace

namespace
{

TEST_F(ReplMovedTest, TheThreeScriptsAreSupported)
{
    EXPECT_EQ(vetoesOf("m/molten_sentry.txt"), QString());
    EXPECT_EQ(vetoesOf("n/nephalia_academy.txt"), QString());
    EXPECT_EQ(vetoesOf("s/sheltered_valley.txt"), QString());
}

TEST_F(ReplMovedTest, MoltenSentryCastOnHeadsIsAFiveTwoWithHaste)
{
    Server_Card *sentry = castAndResolve(players[0], "Molten Sentry");
    ASSERT_NE(sentry, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(sentry->getPT(), QString("5/2"));
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_NE(named(players[0], ZoneNames::STACK, "Molten Sentry"), nullptr);
}

TEST_F(ReplMovedTest, MoltenSentryMovedOnTailsIsATwoFive)
{
    testRng.face = 1;
    Server_Card *sentry = put(players[0], "Molten Sentry");
    ASSERT_NE(sentry, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(sentry->getPT(), QString("2/5"));
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_NE(sentry->getPT(), QString("2/5"));
}

/// @p caster casts Mind Rot at @p victim and answers the victim's card pick, leaving any redirect question open.
TEST_F(ReplMovedTest, NephaliaAcademyRevealsAnOpponentForcedDiscardAndPutsItOnTop)
{
    put(players[0], "Nephalia Academy");
    inHand(players[0], "Test Bear"); // two cards, so the discard is a real pick
    inHand(players[0], "Sheltered Valley");
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_NE(mindRot(players[1], players[0]), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk); // the card to discard
    ASSERT_NE(game->getPendingResolve(), nullptr);        // may reveal it and put it on top instead
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    ASSERT_EQ(undoCmd(players[1]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
}

TEST_F(ReplMovedTest, NephaliaAcademyIgnoresItsControllersOwnDiscard)
{
    put(players[0], "Nephalia Academy");
    inHand(players[0], "Test Bear"); // two cards, so the discard is a real pick
    inHand(players[0], "Sheltered Valley");
    ASSERT_NE(mindRot(players[0], players[0]), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2); // the discard and Mind Rot
}

TEST_F(ReplMovedTest, ShelteredValleySacrificesTheOtherOneAsItEntersAndUndoes)
{
    Server_Card *first = put(players[0], "Sheltered Valley");
    ASSERT_NE(first, nullptr);
    Server_Card *second = put(players[0], "Sheltered Valley");
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Sheltered Valley"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Sheltered Valley"), 1);
    // The sacrifice is part of the enter event, so one undo takes back both: the first Valley stands, the second is in
    // hand again.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Sheltered Valley"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Sheltered Valley"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Sheltered Valley"), 1);
}

// A card that resolves onto the battlefield takes the planned enter path, not the hand-move one.
TEST_F(ReplMovedTest, ShelteredValleyResolvingFromTheStackSacrificesTheOtherOne)
{
    ASSERT_NE(put(players[0], "Sheltered Valley"), nullptr);
    ASSERT_NE(castAndResolve(players[0], "Sheltered Valley"), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Sheltered Valley"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Sheltered Valley"), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Sheltered Valley"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Sheltered Valley"), 0);
}

} // namespace
