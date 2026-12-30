/** @file t8_410_zone_move_replacements_with_small_bodies_test.cpp
 *  @brief TRAIN-T8-410-ZONE-MOVE-REPLACEMENTS-WITH-SMALL-BODIES: Focused slice tests
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    // Eelectrocute shape: the card's own may-play static plus its own exile-instead replacement line.
    {"castwise",
     "Name:Test Castwise\nManaCost:2 R\nTypes:Instant\n"
     "A:SP$ Draw | Defined$ You | NumCards$ 1 | SpellDescription$ Draw a card.\n"
     "S:Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | EffectZone$ Graveyard | MayPlay$ True\n"
     "R:Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ Graveyard | "
     "ReplaceWith$ MoveExile\n"
     "SVar:MoveExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile\n"},
    // The same spell without the replacement line: it resolves into the graveyard.
    {"plain",
     "Name:Test Plain Spell\nManaCost:2 R\nTypes:Instant\n"
     "A:SP$ Draw | Defined$ You | NumCards$ 1 | SpellDescription$ Draw a card.\n"
     "S:Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | EffectZone$ Graveyard | MayPlay$ True\n"},
    // An instant with neither a permission nor a replacement line of its own: only an Effect can let it be cast.
    {"bare", "Name:Test Bare Spell\nManaCost:2 R\nTypes:Instant\n"
             "A:SP$ Draw | Defined$ You | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    // Bösium Strip shape: an Effect holds the may-play permission and the replacement line.
    {"stripper",
     "Name:Test Stripper\nManaCost:3\nTypes:Artifact\n"
     "A:AB$ Effect | ReplacementEffects$ REMoved | StaticAbilities$ STM | SpellDescription$ x\n"
     "SVar:STM:Mode$ Continuous | Affected$ Card.TopGraveyard+Instant+YouCtrl | MayPlay$ True | AffectedZone$ "
     "Graveyard\n"
     "SVar:REMoved:Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ Graveyard "
     "| ReplaceWith$ MoveExile\n"
     "SVar:MoveExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile\n"},
    // Cosmic Intervention's body on a permanent's own line: exile it instead of dying, return it at the end step.
    {"cosmic",
     "Name:Test Cosmic\nManaCost:3\nTypes:Creature Golem\nPT:1/1\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ "
     "Graveyard | ReplaceWith$ Exile\n"
     "SVar:Exile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile | SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | RememberObjects$ ReplacedCard | Mode$ Phase | Phase$ End of Turn | "
     "Execute$ TrigReturn | TriggerDescription$ Return it.\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRemembered | Destination$ Battlefield\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Rest in Peace shape: anything going to a graveyard is exiled instead.
    {"rest", "Name:Test Rest\nManaCost:1 W\nTypes:Enchantment\nR:Event$ Moved | ActiveZones$ Battlefield | "
             "Destination$ Graveyard | ValidCard$ Card | ReplaceWith$ Exile\nSVar:Exile:DB$ ChangeZone | Hidden$ "
             "True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    // Mox Diamond shape: discard a land card to keep it, otherwise it goes to the graveyard.
    {"moxlike",
     "Name:Test Moxlike\nManaCost:0\nTypes:Artifact\n"
     "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ PayBeforeETB\n"
     "SVar:PayBeforeETB:DB$ Discard | DiscardValid$ Land | Mode$ TgtChoose | RememberDiscarded$ True | Optional$ True "
     "| AILogic$ Always | SubAbility$ MoveToGraveyard\n"
     "SVar:MoveToGraveyard:DB$ ChangeZone | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard | "
     "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ MoveToBattlefield\n"
     "SVar:MoveToBattlefield:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
     "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1 | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Remembered$Amount\n"},
    // Lich shape: as it enters, the controller loses life equal to their life total.
    {"lichlike",
     "Name:Test Lichlike\nManaCost:B B B B\nTypes:Enchantment\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LoseLife | "
     "ReplacementResult$ Updated | Description$ As CARDNAME enters, you lose life equal to your life total.\n"
     "SVar:LoseLife:DB$ LoseLife | LifeAmount$ LifeTotal\nSVar:LifeTotal:Count$YourLifeTotal\n"},
};

std::string makeDeck()
{
    DeckList deck;
    const char *names[] = {"Test Bear",       "Test Castwise", "Test Plain Spell", "Test Stripper",
                           "Test Moxlike",    "Forest",        "Test Lichlike",    "Test Rest",
                           "Test Bare Spell", "Test Cosmic",   "Test Wrath"};
    for (int i = 0; i < 36; ++i) {
        deck.addCard(names[i % 11], "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8410ZoneMoveReplacementsWithSmallBodiesTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &gec = item->getGameEvent();
            if (gec.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(gec.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        const Server_CardZone *z = zone(player, zoneName);
        if (!z) {
            return nullptr;
        }
        for (Server_Card *card : z->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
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

    ResponseContainer commandRc{0};

    Response::ResponseCode answerPrompt(Server_Player *player, std::initializer_list<unsigned> options)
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

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, CastwiseSpellCastFromGraveyardIsExiledInstead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Castwise", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(find(p, ZoneNames::STACK, "Test Castwise"), spell);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(find(p, ZoneNames::EXILE, "Test Castwise"), spell);
    EXPECT_EQ(find(p, ZoneNames::GRAVE, "Test Castwise"), nullptr);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, CastwiseSpellUndoReturnsItToTheGraveyardRoute)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Castwise", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(find(p, ZoneNames::EXILE, "Test Castwise"), spell);
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    // The spell is back where the resolve found it (the stack), ready to resolve again.
    EXPECT_EQ(find(p, ZoneNames::STACK, "Test Castwise"), spell);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, PlainSpellCastFromGraveyardResolvesIntoTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Plain Spell", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(find(p, ZoneNames::GRAVE, "Test Plain Spell"), spell);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, EffectPermissionExilesTheSpellItLetCast)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *holder = put(p, "Test Stripper", ZoneNames::TABLE);
    ASSERT_NE(holder, nullptr);
    // Activate the ability whose resolve creates the Effect holding the may-play permission and the replacement
    // line; the effect carries no abilities of its own, so it has no card of its own.
    GameEventStorage activated;
    Command_ActivateAbility act;
    act.set_card_id(holder->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    EXPECT_EQ(p->cmdActivateAbility(act, rc, activated), Response::RespOk);
    ASSERT_FALSE(zone(p, ZoneNames::STACK)->getCards().isEmpty());
    Server_Card *ability = zone(p, ZoneNames::STACK)->getCards().last();
    EXPECT_EQ(resolve(p, ability, activated), Response::RespOk);
    Server_Card *spell = put(p, "Test Bare Spell", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(find(p, ZoneNames::EXILE, "Test Bare Spell"), spell);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, TwoPermissionsForOneSpellLeaveTheRouteToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *holder = put(p, "Test Stripper", ZoneNames::TABLE);
    ASSERT_NE(holder, nullptr);
    GameEventStorage activated;
    Command_ActivateAbility act;
    act.set_card_id(holder->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    EXPECT_EQ(p->cmdActivateAbility(act, rc, activated), Response::RespOk);
    ASSERT_FALSE(zone(p, ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(resolve(p, zone(p, ZoneNames::STACK)->getCards().last(), activated), Response::RespOk);
    // The spell has its own graveyard permission too, so two permissions would let it be cast: which one was used
    // is not known, so the exile line is not applied on a guess.
    Server_Card *spell = put(p, "Test Plain Spell", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(find(p, ZoneNames::EXILE, "Test Plain Spell"), nullptr);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, AutomationOffLeavesTheSpellRouteManual)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Castwise", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    // Without automation the player resolves the spell by hand; a redirect is only planned with automation on.
    EXPECT_EQ(moveCmd(p, spell, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(find(p, ZoneNames::GRAVE, "Test Castwise"), spell);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, DiscardingALandKeepsTheMoxLikeCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *land = put(p, "Forest", ZoneNames::HAND);
    Server_Card *mox = put(p, "Test Moxlike", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(mox, nullptr);
    EXPECT_EQ(moveCmd(p, mox, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterPayBefore);
    ASSERT_GE(pending->spec.options.size(), 1);
    EXPECT_EQ(answerPrompt(p, {0}), Response::RespOk);
    EXPECT_NE(find(p, ZoneNames::TABLE, "Test Moxlike"), nullptr);
    EXPECT_EQ(find(p, ZoneNames::GRAVE, "Test Moxlike"), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1) << "the discarded land";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().first()->getName(), QString("Forest"));
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, DiscardedLandIsExiledUnderAGraveyardReplacement)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Rest", ZoneNames::TABLE), nullptr);
    Server_Card *land = put(p, "Forest", ZoneNames::HAND);
    Server_Card *mox = put(p, "Test Moxlike", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(mox, nullptr);
    EXPECT_EQ(moveCmd(p, mox, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    if (game->getPendingResolve()) {
        EXPECT_EQ(answerPrompt(p, {0}), Response::RespOk);
    }
    EXPECT_EQ(find(p, ZoneNames::GRAVE, "Forest"), nullptr) << "the discard must not skip Rest in Peace";
    ASSERT_NE(find(p, ZoneNames::EXILE, "Forest"), nullptr);
    // The exiled land is recorded, so undo brings it back to hand.
    GameEventStorage ges;
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    EXPECT_EQ(find(p, ZoneNames::EXILE, "Forest"), nullptr);
    EXPECT_NE(find(p, ZoneNames::HAND, "Forest"), nullptr);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, DecliningTheDiscardSendsTheMoxLikeCardToTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *mox = put(p, "Test Moxlike", ZoneNames::HAND);
    ASSERT_NE(mox, nullptr);
    EXPECT_EQ(moveCmd(p, mox, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answerPrompt(p, {}), Response::RespOk);
    EXPECT_EQ(find(p, ZoneNames::TABLE, "Test Moxlike"), nullptr);
    EXPECT_NE(find(p, ZoneNames::GRAVE, "Test Moxlike"), nullptr);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, EnterLoseLifeTakesTheWholeLifeTotal)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *lich = put(p, "Test Lichlike", ZoneNames::HAND);
    ASSERT_NE(lich, nullptr);
    ASSERT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(moveCmd(p, lich, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_NE(find(p, ZoneNames::TABLE, "Test Lichlike"), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 0);
}

TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, StoredGrantEffectHostCountsAsTheCastSource)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Stripper", ZoneNames::TABLE);
    Server_Card *spell = put(p, "Test Bare Spell", ZoneNames::GRAVE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(spell, nullptr);
    // A stored grant for a remembered card (Quintorius, Loremaster) has no source permanent, only the Effect's host.
    game->getPlayBook().noteCastSources(spell, {}, {QPointer<QObject>(host)});
    CardToMove cast;
    cast.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&cast}, zone(p, ZoneNames::STACK), 0, 0), Response::RespOk);
    const QList<const Server_Card *> sources = game->getPlayBook().castSourcesOf(spell);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources.first(), host);
}

} // namespace

// The destroy handler cannot run a Moved body's follow-up (the delayed return) yet, so a line with one is refused
// there and left to the player: the permanent stays where it was and nothing is half done.
TEST_F(T8410ZoneMoveReplacementsWithSmallBodiesTest, DestroyingAPermanentWithAFollowUpBodyIsLeftToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *golem = put(p, "Test Cosmic", ZoneNames::TABLE);
    ASSERT_NE(golem, nullptr);
    Server_Card *wrath = put(p, "Test Wrath", ZoneNames::HAND);
    ASSERT_NE(wrath, nullptr);
    EXPECT_EQ(moveCmd(p, wrath, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    GameEventStorage ges;
    resolve(p, wrath, ges);
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("resolve it by hand"))) << noticeText(ges).toStdString();
    EXPECT_EQ(find(p, ZoneNames::TABLE, "Test Cosmic"), golem);
    EXPECT_EQ(find(p, ZoneNames::GRAVE, "Test Cosmic"), nullptr);
    EXPECT_EQ(find(p, ZoneNames::EXILE, "Test Cosmic"), nullptr);
}

namespace
{
rules::ReplacementSpec parseMovedLine(const QString &line, const QMap<QString, QString> &svars)
{
    rules::CardFace f;
    f.replacements.append(rules::ScriptAbility::parse(line));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return rules::ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

// Cosmic Intervention shape: exile instead of dying, then a delayed trigger returns the card at the next end step.
TEST(T8410ParseTest, ExileWithDelayedReturnIsAMoveBody)
{
    const rules::ReplacementSpec s = parseMovedLine(
        "Event$ Moved | ValidCard$ Permanent.YouCtrl | Origin$ Battlefield | Destination$ Graveyard | ReplaceWith$ "
        "Exile",
        {{"Exile", "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile | SubAbility$ DBDelay"},
         {"DBDelay", "DB$ DelayedTrigger | RememberObjects$ ReplacedCard | Mode$ Phase | Phase$ End of Turn | "
                     "Execute$ TrigReturn | TriggerDescription$ Return it."},
         {"TrigReturn", "DB$ ChangeZone | Defined$ Remembered | Destination$ Battlefield"}});
    EXPECT_EQ(s.kind, rules::ReplacementSpec::MoveBodyLine)
        << s.label.toStdString() << " " << s.moveBody.reasons.join(",").toStdString();
}
