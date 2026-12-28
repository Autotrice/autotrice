/** @file play_valid_exiled_test.cpp
 *  @brief PLAY-EXILED-WITH: Play Valid$ Card.ExiledWithSource | ValidZone$ Exile casts only the cards the source
 *         exiled, with undo. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *const kScripts[][2] = {
    {"keeper",
     "Name:Test Keeper\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | "
     "ChangeType$ Sorcery.YouOwn | ChangeNum$ 2 | Mandatory$ True\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Valid$ Card.ExiledWithSource | ValidZone$ Exile | ValidSA$ Spell | "
     "WithoutManaCost$ True\n"},
    {"keeper_perm",
     "Name:Test Perm Keeper\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | "
     "ChangeType$ Sorcery.YouOwn | ChangeNum$ 2 | Mandatory$ True\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Valid$ Permanent.ExiledWithSource | ValidZone$ Exile | ValidSA$ Spell | "
     "WithoutManaCost$ True\n"},
    {"keeper_two",
     "Name:Test Two Keeper\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | "
     "ChangeType$ Sorcery.YouOwn | ChangeNum$ 3 | Mandatory$ True\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Valid$ Card.ExiledWithSource | ValidZone$ Exile | ValidSA$ Spell | Amount$ 2 | "
     "Optional$ True | WithoutManaCost$ True\n"},
    {"two_drop", "Name:Test Two Drop\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"three_drop", "Name:Test Three Drop\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"five_drop", "Name:Test Five Drop\nManaCost:4 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Three Drop", "Test Five Drop", "Test Keeper", "Test Perm Keeper", "Test Two Drop", "Test Two Keeper"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest promptRequestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class PlayValidExiledTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(bool automate)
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
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        for (const char *fromName : {ZoneNames::DECK, ZoneNames::HAND}) {
            Server_CardZone *from = player->getZones().value(fromName);
            Server_CardZone *dest = player->getZones().value(destZoneName);
            if (from == dest) {
                continue;
            }
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                    return dest->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : player->getZones().value(zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }

    /// Moves a card from hand onto the battlefield as a client would, so its enter trigger is offered.
    Server_Card *enter(const QString &name)
    {
        Server_Player *me = players[0];
        Server_Card *card = moveFromDeck(me, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(me->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(me->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(me->processGameCommand(command, rc, ges), Response::RespOk);
        return me->getZones().value(ZoneNames::TABLE)->getCards().last();
    }

    void leaveBattlefield(Server_Card *keeper)
    {
        Server_Player *me = players[0];
        GameCommand command;
        auto *die = command.MutableExtension(Command_MoveCard::ext);
        die->set_start_player_id(me->getPlayerId());
        die->set_start_zone(ZoneNames::TABLE);
        die->mutable_cards_to_move()->add_card()->set_card_id(keeper->getId());
        die->set_target_player_id(me->getPlayerId());
        die->set_target_zone(ZoneNames::GRAVE);
        die->set_x(0);
        die->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage dieGes;
        ASSERT_EQ(me->processGameCommand(command, rc, dieGes), Response::RespOk);
    }

    Server_Card *offeredTrigger() const
    {
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Resolves @p spell, picks the first option of the card prompt, and checks that one sorcery was cast.
    void resolveAndPick(Server_Card *spell)
    {
        Server_Player *me = players[0];
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(me, spell, ges), Response::RespOk);
        const Event_PromptRequest req = promptRequestOf(ges);
        ASSERT_TRUE(req.has_prompt());
        EXPECT_EQ(req.prompt().options_size(), 2);
        GameEventStorage answerGes;
        ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
        EXPECT_NE(inZone(me, ZoneNames::STACK, "Test Three Drop"), inZone(me, ZoneNames::STACK, "Test Five Drop"));
        EXPECT_NE(inZone(me, ZoneNames::EXILE, "Test Three Drop"), inZone(me, ZoneNames::EXILE, "Test Five Drop"));
    }
};

TEST(PlayValidExiledSupport, ExiledWithSourcePoolIsAutomatedOnlyFromExile)
{
    const auto supported = [](const char *tail) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:T\nManaCost:U\nTypes:Sorcery\nA:SP$ Play | ValidSA$ Spell | %1\n").arg(tail));
        return rules::checkSupport(script.faces.first()).abilities.first().supported;
    };
    EXPECT_TRUE(supported("Valid$ Card.ExiledWithSource | ValidZone$ Exile"));
    EXPECT_TRUE(supported("Valid$ Ally.YouOwn+ExiledWithSource | ValidZone$ Exile"));
    EXPECT_FALSE(supported("Valid$ Card.ExiledWithSource | ValidZone$ Hand"));
    EXPECT_FALSE(supported("Valid$ Card.ExiledWithSource | ValidZone$ Exile,Hand"));
    EXPECT_FALSE(supported("Valid$ Card.Bogus+ExiledWithSource | ValidZone$ Exile"));
    // Exile is public, so an exile-only pool needs no ownership term (automated by #1687); a graveyard pool still
    // has to say whose card it is.
    EXPECT_TRUE(supported("Valid$ Card.Colorless | ValidZone$ Exile"));
    EXPECT_FALSE(supported("Valid$ Card.Colorless | ValidZone$ Graveyard"));
    EXPECT_TRUE(supported("Valid$ Permanent.ExiledWithSource | ValidZone$ Exile"));
    EXPECT_FALSE(supported("Valid$ Card.!ExiledWithSource | ValidZone$ Exile"));
    EXPECT_FALSE(supported("Valid$ Card.YouOwn+!ExiledWithSource | ValidZone$ Exile"));
    EXPECT_FALSE(supported("Valid$ Card.ExiledWithSource+YouOwn | ValidZone$ Hand"));
    EXPECT_FALSE(supported("Valid$ Card.ExiledWithSource+YouOwn | ValidZone$ Graveyard"));
}

TEST_F(PlayValidExiledTest, PermanentSelectorDoesNotMatchSorceriesInExile)
{
    startGame(true);
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Five Drop", ZoneNames::GRAVE);
    Server_Card *keeper = enter("Test Perm Keeper");
    Server_Card *exileOffer = offeredTrigger();
    ASSERT_NE(exileOffer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, exileOffer, ges), Response::RespOk);
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
    leaveBattlefield(keeper);
    Server_Card *playOffer = offeredTrigger();
    ASSERT_NE(playOffer, nullptr);
    GameEventStorage playGes;
    resolveCard(me, playOffer, playGes);
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Five Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayValidExiledTest, UndoUnderRealCommandsKeepsTheExiledWithLink)
{
    startGame(true);
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Five Drop", ZoneNames::GRAVE);
    Server_Card *keeper = enter("Test Keeper");
    Server_Card *exileOffer = offeredTrigger();
    ASSERT_NE(exileOffer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, exileOffer, ges), Response::RespOk);
    leaveBattlefield(keeper);
    Server_Card *playOffer = offeredTrigger();
    ASSERT_NE(playOffer, nullptr);
    resolveAndPick(playOffer);
    GameEventStorage recomputeGes;
    game->recomputeStatics(recomputeGes); // prunes the record of the card that left exile
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    game->recomputeStatics(recomputeGes);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
    int links = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        links += entry.exiledWith ? 1 : 0;
    }
    EXPECT_EQ(links, 2);
    // Still castable from exile.
    Server_Card *again = offeredTrigger();
    ASSERT_NE(again, nullptr);
    resolveAndPick(again);
}

TEST_F(PlayValidExiledTest, CastsACardExiledWithTheSourceAndNoOther)
{
    startGame(true);
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Five Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Two Drop", ZoneNames::EXILE);
    Server_Card *keeper = enter("Test Keeper");
    Server_Card *exileOffer = offeredTrigger();
    ASSERT_NE(exileOffer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, exileOffer, ges), Response::RespOk);
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));

    GameCommand command;
    auto *die = command.MutableExtension(Command_MoveCard::ext);
    die->set_start_player_id(me->getPlayerId());
    die->set_start_zone(ZoneNames::TABLE);
    die->mutable_cards_to_move()->add_card()->set_card_id(keeper->getId());
    die->set_target_player_id(me->getPlayerId());
    die->set_target_zone(ZoneNames::GRAVE);
    die->set_x(0);
    die->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage dieGes;
    ASSERT_EQ(me->processGameCommand(command, rc, dieGes), Response::RespOk);

    Server_Card *playOffer = offeredTrigger();
    ASSERT_NE(playOffer, nullptr);
    resolveAndPick(playOffer);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Two Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

// Optional$ Play with Amount$ 2 is "up to two": taking one card is allowed.
TEST_F(PlayValidExiledTest, OptionalPlayTakesUpToTheAmount)
{
    startGame(true);
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Two Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Five Drop", ZoneNames::GRAVE);
    Server_Card *keeper = enter("Test Two Keeper");
    Server_Card *exileOffer = offeredTrigger();
    ASSERT_NE(exileOffer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, exileOffer, ges), Response::RespOk);
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Two Drop"));
    leaveBattlefield(keeper);
    Server_Card *playOffer = offeredTrigger();
    ASSERT_NE(playOffer, nullptr);
    GameEventStorage playGes;
    ASSERT_EQ(resolveCard(me, playOffer, playGes), Response::RespOk);
    Event_PromptRequest req = promptRequestOf(playGes);
    ASSERT_TRUE(req.has_prompt());
    if (req.prompt().kind() == ServerInfo_Prompt::CONFIRM) {
        GameEventStorage yesGes;
        ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, yesGes), Response::RespOk);
        req = promptRequestOf(yesGes);
        ASSERT_TRUE(req.has_prompt());
    }
    EXPECT_EQ(req.prompt().min(), 0u) << "up to two: taking one is allowed";
    EXPECT_EQ(req.prompt().max(), 2u);
    GameEventStorage pickGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, pickGes), Response::RespOk);
    int exiled = 0;
    for (const char *name : {"Test Two Drop", "Test Three Drop", "Test Five Drop"}) {
        exiled += inZone(me, ZoneNames::EXILE, name) ? 1 : 0;
    }
    EXPECT_EQ(exiled, 2) << "one of the three was cast";
}

} // namespace
