/** @file t8_555_aftermath_test.cpp
 *  @brief t8-555 (block 12b): Aftermath. The second half of a split card is cast only from the graveyard (for its own
 *         cost, X included) and exiled when it leaves the stack; the first half is cast from hand only. Scripts are
 *         Cut // Ribbons as Forge writes them.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"cut",
     "Name:Cut\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ stand-in for Cut\n"
     "AlternateMode:Split\n\nALTERNATE\n\n"
     "Name:Ribbons\nManaCost:X B B\nTypes:Sorcery\nK:Aftermath\n"
     "A:SP$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X | SpellDescription$ Each opponent loses X life.\n"
     "SVar:X:Count$xPaid\n"},
    {"echo",
     "Name:Yard Echo\nManaCost:R\nTypes:Sorcery\n"
     "A:SP$ Pump | ValidTgts$ Instant.YouCtrl,Sorcery.YouCtrl | TgtZone$ Graveyard | TgtPrompt$ Select | "
     "KW$ Flashback | PumpZone$ Graveyard\n"},
    {"pass",
     "Name:Yard Pass\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"jodah",
     "Name:Test Jodah\nManaCost:1 U R W\nTypes:Legendary Creature Human Wizard\nPT:4/3\n"
     "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | Description$ x\n"},
    {"lead",
     "Name:Test Destined\nManaCost:1 B\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\nAlternateMode:Split\n\n"
     "ALTERNATE\n\nName:Test Lead\nManaCost:1 B\nTypes:Sorcery\nK:Aftermath\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Cut // Ribbons", "main");
    }
    deck.addCard("Yard Echo", "main");
    deck.addCard("Yard Pass", "main");
    deck.addCard("Test Jodah", "main");
    deck.addCard("Test Destined // Test Lead", "main");
    deck.addCard("Forest", "main");
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class T8555AftermathTest : public ::testing::Test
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
        keepAllOpeningHands(game);
        game->setActivePhase(3); // first main phase: a sorcery may be cast
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library into @p to as @p face and returns it there.
    static Server_Card *moveTo(Server_Player *player, const QString &name, const char *to, const char *face = nullptr)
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
                if (face) {
                    move.set_active_face(face);
                }
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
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

    /// Casts by dragging the graveyard or hand card onto the stack as @p face and returns it there.
    Server_Card *castAs(Server_Player *player, Server_Card *card, const char *face)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        move.set_active_face(face);
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, card->getZone(), {&move}, zone(player, ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const Server_Counter *c : player->getCounters()) {
            const QString name = c->getName();
            if (name == QLatin1String("w") || name == QLatin1String("u") || name == QLatin1String("b") ||
                name == QLatin1String("r") || name == QLatin1String("g") || name == QLatin1String("x")) {
                n += c->getCount();
            }
        }
        return n;
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    /// Pays with a chosen payment of @p black black mana and @p red red mana, for @p x when it is not negative.
    Response::ResponseCode pay(Server_Player *player, Server_Card *spell, int black, int red, int x = -1)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.mutable_payment()->set_b(black);
        cmd.mutable_payment()->set_r(red);
        if (x >= 0) {
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPayCost(cmd, rc, ges);
    }

    static int lifeOf(Server_Player *player)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String("life")) {
                return c->getCount();
            }
        }
        return -1;
    }

    Response::ResponseCode answerPrompt(Server_Player *player, const QList<int> &options)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        EXPECT_NE(prompt, nullptr);
        if (!prompt) {
            return Response::RespContextError;
        }
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        for (const int option : options) {
            answer.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(answer, rc, ges);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Aims @p spell on @p player's stack at @p target, as a client's arrow does.
    static void aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// Casts @p card onto the stack as @p face through the command path (runs beginManualPlay and flushPlayState).
    Server_Card *castThroughCommand(Server_Player *player, Server_Card *card, const char *face)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(card->getZone()->getName().toStdString());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        auto *entry = move->mutable_cards_to_move()->add_card();
        entry->set_card_id(card->getId());
        entry->set_active_face(face);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// Resolves @p card through the command path (runs flushPlayState so grants and exile offers take effect).
    Response::ResponseCode resolveThroughCommand(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        const auto code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST(T8555AltCastSpec, BareAftermathIsSupported)
{
    const rules::AltCastSpec aftermath = rules::AltCastSpec::parse(QStringLiteral("Aftermath"));
    EXPECT_EQ(aftermath.kind, rules::AltCastSpec::Aftermath);
    EXPECT_TRUE(aftermath.isSupported());
    EXPECT_FALSE(rules::AltCastSpec::parse(QStringLiteral("Aftermath:1")).isSupported());
}

TEST_F(T8555AftermathTest, RibbonsFromTheGraveyardPaysXIsExiledAndUndoes)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Cut // Ribbons"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Ribbons");
    ASSERT_NE(spell, nullptr);
    addPool("b", 4);
    const int before = lifeOf(players[1]);
    ASSERT_EQ(pay(players[0], spell, 4, 0, 2), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before - 2) << "each opponent loses X life";
    const auto notices = noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason(), "aftermath");
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(lifeOf(players[1]), before);
    GameEventStorage undoManaGes;
    ASSERT_EQ(undoMana(players[0], undoManaGes), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 4);
}

TEST_F(T8555AftermathTest, AftermathIsStillExiledWithJodahOut)
{
    startGame();
    ASSERT_NE(moveTo(players[0], QStringLiteral("Test Jodah"), ZoneNames::TABLE), nullptr);
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Destined // Test Lead"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Test Lead");
    ASSERT_NE(spell, nullptr);
    addPool("b", 2);
    ASSERT_EQ(pay(players[0], spell, 2, 0), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason(), "aftermath");
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE));
}

TEST_F(T8555AftermathTest, CutFromHandResolvesAndGoesToTheGraveyard)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Cut // Ribbons"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Cut");
    ASSERT_NE(spell, nullptr);
    addPool("r", 2);
    ASSERT_EQ(pay(players[0], spell, 0, 2), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED).isEmpty());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(T8555AftermathTest, RibbonsFromHandIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Cut // Ribbons"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Ribbons");
    ASSERT_NE(spell, nullptr);
    addPool("b", 2);
    EXPECT_EQ(pay(players[0], spell, 2, 0, 0), Response::RespContextError);
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(T8555AftermathTest, CutFromTheGraveyardIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Cut // Ribbons"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Cut");
    ASSERT_NE(spell, nullptr);
    addPool("r", 2);
    EXPECT_EQ(pay(players[0], spell, 0, 2), Response::RespContextError);
    EXPECT_EQ(totalPool(players[0]), 2);
}

TEST_F(T8555AftermathTest, CutWithGrantedFlashbackFromGraveyardSucceeds)
{
    startGame();

    Server_Card *card = moveTo(players[0], QStringLiteral("Cut // Ribbons"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);

    // Grant Flashback to Cut // Ribbons via the real Snapcaster / Pump Flashback-grant path.
    Server_Card *echo = moveTo(players[0], QStringLiteral("Yard Echo"), ZoneNames::STACK);
    ASSERT_NE(echo, nullptr);
    aim(players[0], echo, card);
    GameEventStorage grantGes;
    ASSERT_EQ(resolveThroughCommand(players[0], echo, grantGes), Response::RespOk);

    const auto perms = serverrules::playPermissionsOf(game, server.library, players[0]->getPlayerId());
    const bool offered = std::any_of(perms.cbegin(), perms.cend(), [&](const serverrules::PlayPermission &p) {
        return p.cardId == card->getId() && p.zone == QLatin1String(ZoneNames::GRAVE) &&
               p.cardPlayerId == players[0]->getPlayerId();
    });
    ASSERT_TRUE(offered) << "Snapcaster-style Flashback grant must offer a split Aftermath card in the graveyard";

    // Cast the front half "Cut" from the graveyard through Command_MoveCard.
    Server_Card *spell = castThroughCommand(players[0], card, "Cut");
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(spell->getExileInsteadOfGrave());

    // Pay Cut's mana cost (1 R).
    addPool("r", 2);
    ASSERT_EQ(pay(players[0], spell, 0, 2), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);

    // Resolve Cut and verify Flashback exile.
    const int lifeBefore = lifeOf(players[0]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolveThroughCommand(players[0], spell, resolveGes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), lifeBefore + 1);
    const auto notices = noticesOf(resolveGes, Event_GameLogNotice::ALT_CAST_EXILED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason(), "flashback");
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE));

    // Undo resolve and mana payment cleanly.
    GameCommand undoCmd;
    undoCmd.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage undoGes;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->processGameCommand(undoCmd, rc, undoGes), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_TRUE(card->getExileInsteadOfGrave());
    EXPECT_EQ(lifeOf(players[0]), lifeBefore);
    GameEventStorage undoManaGes;
    ASSERT_EQ(undoMana(players[0], undoManaGes), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 2);
}

TEST_F(T8555AftermathTest, CutWithMayPlayFromGraveyardResolvesToGraveyard)
{
    startGame();

    Server_Card *pass = moveTo(players[0], QStringLiteral("Yard Pass"), ZoneNames::TABLE);
    ASSERT_NE(pass, nullptr);
    Server_Card *card = moveTo(players[0], QStringLiteral("Cut // Ribbons"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);

    Server_Card *spell = castThroughCommand(players[0], card, "Cut");
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(spell->getExileInsteadOfGrave());

    addPool("r", 2);
    ASSERT_EQ(pay(players[0], spell, 0, 2), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolveThroughCommand(players[0], spell, resolveGes), Response::RespOk);
    EXPECT_TRUE(noticesOf(resolveGes, Event_GameLogNotice::ALT_CAST_EXILED).isEmpty());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::GRAVE));
}

} // namespace
