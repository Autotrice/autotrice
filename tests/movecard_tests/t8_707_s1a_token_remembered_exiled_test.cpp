/** @file t8_707_s1a_token_remembered_exiled_test.cpp
 *  @brief `TokenRemembered$ ExiledCards` and `ImprintTokens$ True` on a trigger's Token link: the token remembers the
 *         card the `ExileAnyGrave` cost exiled and is imprinted on the source; both are undone with the resolve.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Timothar's shape, made up: when another creature of ours dies, exile it from the graveyard as the cost; each
    // token remembers it and is imprinted on this permanent, where the next link reads it.
    {"baron",
     "Name:Test Baron\nManaCost:3 B\nTypes:Creature Vampire\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:AB$ Token | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | TokenRemembered$ ExiledCards | "
     "TokenScript$ tok_goblin | ImprintTokens$ True\n"},
    // The same without the imprint: only the token's own memory.
    {"quiet baron",
     "Name:Test Quiet Baron\nManaCost:3 B\nTypes:Creature Vampire\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:AB$ Token | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | "
     "TokenRemembered$ ExiledCards | TokenScript$ tok_goblin\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Baron", "main");
    deck.addCard("Test Quiet Baron", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class TokenRememberedExiledTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("tok_goblin", "Name:Goblin\nManaCost:no cost\nTypes:Creature Goblin\nPT:1/1\n");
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
                          .spectatorsAllowed = false,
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

    int lifeOf(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Gives @p player one mana of each type in @p types (WUBRGC letters) and returns their counter ids.
    QList<int> giveMana(Server_Player *player, const QString &types)
    {
        QList<int> ids;
        for (const QChar type : types) {
            const int id = ManaTapper::counterIdFor(player, type);
            EXPECT_GE(id, 0);
            if (id >= 0) {
                EXPECT_TRUE(player->getCounters().value(id)->setCount(1));
                ids.append(id);
            }
        }
        return ids;
    }

    int manaOf(Server_Player *player, QChar type) const
    {
        const int id = ManaTapper::counterIdFor(player, type);
        return id < 0 ? 0 : player->getCounters().value(id)->getCount();
    }

    int count(Server_Player *p, const char *zoneName, const QString &name) const
    {
        int n = 0;
        for (const Server_Card *c : zone(p, zoneName)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
    Server_Card *place(Server_Player *p, const QString &name, const char *to)
    {
        return put(p, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers every question left with the first option (the picks of a cost paid through its own effect link).
    void finish()
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
            ASSERT_EQ(answer({0}), Response::RespOk);
        }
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

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    }
};

/// Resolves the one offer and answers "pay"; returns whether a question was asked at all.
#define RESOLVE_PAYING()                                                                                               \
    do {                                                                                                               \
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);                                    \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";                                          \
        ASSERT_EQ(answer({0}), Response::RespOk);                                                                      \
        finish();                                                                                                      \
        EXPECT_EQ(game->getPendingResolve(), nullptr);                                                                 \
    } while (0)

#define RESOLVE_DECLINING()                                                                                            \
    do {                                                                                                               \
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);                                    \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";                                          \
        ASSERT_EQ(answer({1}), Response::RespOk);                                                                      \
        EXPECT_EQ(game->getPendingResolve(), nullptr);                                                                 \
    } while (0)

} // namespace

/// Resolves the one offer and answers "pay" once; the imprint link is planned after the Token step, so the resolve
/// may still be open (it needs no answer of its own) when this returns.
#define PAY_ONCE()                                                                                                     \
    do {                                                                                                               \
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);                                    \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";                                          \
        ASSERT_EQ(answer({0}), Response::RespOk);                                                                      \
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is left open";                                       \
    } while (0)

/// The Test Baron on the table, a bear of ours dying so the baron's trigger is offered.
#define BARON_AND_DEAD_BEAR(baronName)                                                                                 \
    startGame();                                                                                                       \
    Server_Card *baron = place(players[0], QStringLiteral(baronName), ZoneNames::TABLE);                               \
    Server_Card *bear = place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);                              \
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);                        \
    ASSERT_EQ(offers(players[0]).size(), 1);

TEST_F(TokenRememberedExiledTest, TheTokenRemembersTheExiledCardAndIsImprintedOnTheSource)
{
    BARON_AND_DEAD_BEAR("Test Baron")
    PAY_ONCE();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 0);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 1);
    Server_Card *token = nullptr;
    for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (each->getName() == QLatin1String("Goblin")) {
            token = each;
        }
    }
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->isRememberedKnown());
    ASSERT_EQ(token->getRememberedCards().size(), 1);
    EXPECT_EQ(token->getRememberedCards().first()->getName(), QLatin1String("Test Bear"));
    EXPECT_EQ(token->getRememberedCards().first()->getZone()->getName(), QLatin1String(ZoneNames::EXILE));
    ASSERT_EQ(baron->getImprintedCards().size(), 1);
    EXPECT_EQ(baron->getImprintedCards().first(), token);

    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 0) << "the token goes with the resolve";
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1) << "cost and effect undo as one";
    EXPECT_TRUE(baron->getImprintedCards().isEmpty()) << "the imprint is undone too";
}

TEST_F(TokenRememberedExiledTest, WithoutImprintTheSourceKeepsNothing)
{
    BARON_AND_DEAD_BEAR("Test Quiet Baron")
    RESOLVE_PAYING();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 1);
    EXPECT_TRUE(baron->getImprintedCards().isEmpty());
    for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (each->getName() == QLatin1String("Goblin")) {
            EXPECT_EQ(each->getRememberedCards().size(), 1);
        }
    }
}

TEST_F(TokenRememberedExiledTest, DecliningTheCostMakesNoTokenAndNothingIsRemembered)
{
    BARON_AND_DEAD_BEAR("Test Baron")
    RESOLVE_DECLINING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1);
    EXPECT_TRUE(baron->getImprintedCards().isEmpty());
}

TEST_F(TokenRememberedExiledTest, ParserAcceptsOnlyTheFormTheServerRuns)
{
    const QString head = QStringLiteral("Name:Test\nTypes:Creature Vampire\nPT:1/1\n"
                                        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                        "ValidCard$ Creature.Other+YouCtrl | TriggerZones$ Battlefield | "
                                        "Execute$ TrigToken\n");
    const QString refused = QStringLiteral("token-param:Token.TokenRemembered");
    const QString ok = QStringLiteral("SVar:TrigToken:AB$ Token | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | "
                                      "TokenRemembered$ ExiledCards | TokenScript$ tok_goblin\n");
    EXPECT_EQ(reasonsOf(head + ok), QStringList());
    // Not the cost's exiled cards, or no exile cost to read them from.
    EXPECT_TRUE(reasonsOf(head + QString(ok).replace("ExiledCards", "Remembered")).contains(refused));
    EXPECT_TRUE(reasonsOf(QStringLiteral("Name:Test\nTypes:Artifact\nA:AB$ Token | Cost$ 1 | TokenRemembered$ "
                                         "ExiledCards | TokenScript$ tok_goblin\n"))
                    .contains(refused));
    EXPECT_TRUE(reasonsOf(QStringLiteral("Name:Test\nTypes:Sorcery\nA:SP$ Token | TokenRemembered$ ExiledCards | "
                                         "TokenScript$ tok_goblin\n"))
                    .contains(refused));
    // A later link reading the resolve's memory would read the wrong set.
    const QString reads = ok.trimmed() + QStringLiteral(" | SubAbility$ DBRead\nSVar:DBRead:DB$ Pump | Defined$ "
                                                        "Remembered | NumAtt$ 1\n");
    EXPECT_TRUE(reasonsOf(head + reads).contains(refused));
    // Reading what was imprinted after the pause is not run with this memory yet, so it stays refused.
    const QString imprinted = ok.trimmed() + QStringLiteral(" | ImprintTokens$ True | SubAbility$ DBRead\nSVar:DBRead:"
                                                            "DB$ Pump | Defined$ Imprinted | NumAtt$ 1\n");
    EXPECT_TRUE(reasonsOf(head + imprinted).contains(refused));
}
