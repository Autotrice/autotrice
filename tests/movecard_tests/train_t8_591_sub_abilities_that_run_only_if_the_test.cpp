/** @file train_t8_591_sub_abilities_that_run_only_if_the_test.cpp
 *  @brief train-t8-591: a later link gated on the chain's one target (ConditionDefined$ Targeted) reads the target's
 *         last-known facts once an earlier link has destroyed or exiled it (CR 608.2h). Scripts are the Forge text of
 *         Prophesied End, Faller's Faithful and Unyielding Gatekeeper, plus spell forms the server resolves.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library; a standalone test defines it itself.
RNG_Abstract *rng = nullptr;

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

const char *kScripts[][2] = {
    {"page", "Name:Test Page\nManaCost:2\nTypes:Sorcery\n"},
    {"bear", "Name:Test Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"end", "Name:Test End\nManaCost:1 W\nTypes:Instant\n"
            "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
            "SVar:DBDraw:DB$ Draw | Defined$ TargetedController | ConditionDefined$ Targeted | "
            "ConditionPresent$ Card.!attacking\n"},
    {"faithful", "Name:Test Faithful\nManaCost:2 B\nTypes:Sorcery\n"
                 "A:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ 2 | Defined$ TargetedController | ConditionDefined$ Targeted | "
                 "ConditionPresent$ Card.!wasDealtDamageThisTurn\n"},
    {"exile", "Name:Test Exile\nManaCost:1 W\nTypes:Instant\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
              "SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ TargetedController | ConditionDefined$ Targeted | "
              "ConditionPresent$ Card.YouCtrl\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Creature Golem\nPT:2/2\nK:Indestructible\n"},
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Creature Wall\nPT:0/9\n"},
    // Unyielding Gatekeeper's chain on an enters trigger.
    {"keeper", "Name:Test Keeper\nManaCost:1 W\nTypes:Creature Elephant\nPT:3/2\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigExile | TriggerDescription$ x\n"
               "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Permanent.nonLand+Other | Origin$ Battlefield | "
               "Destination$ Exile | RememberChanged$ True | SubAbility$ DBReturn\n"
               "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | ConditionDefined$ Targeted | "
               "GainControl$ True | ConditionPresent$ Card.YouCtrl | Destination$ Battlefield | SubAbility$ DBToken\n"
               "SVar:DBToken:DB$ Token | TokenScript$ wu_2_2_detective_test | TokenOwner$ TargetedController | "
               "ConditionDefined$ Targeted | ConditionPresent$ Card.YouCtrl | ConditionCompare$ EQ0 | "
               "SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Megatron, Destructive Force's shape: a remembered number gates the transform that follows the damage.
    {"tyrant", "Name:Test Tyrant\nManaCost:2 R\nTypes:Creature Robot\nPT:4/4\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigDamage | TriggerDescription$ x\n"
               "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Creature.Other | NumDmg$ 5 | "
               "ExcessDamage$ TargetedController | RememberRedirectedExcess$ True | SubAbility$ DBTurn\n"
               "SVar:DBTurn:DB$ SetState | Defined$ Self | Mode$ Transform | "
               "ConditionCheckSVar$ Count$RememberedNumber\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Tank\nTypes:Artifact Vehicle\nPT:4/5\n"},
};

const char *kProphesiedEnd =
    "Name:Prophesied End\nManaCost:1 W\nTypes:Instant\n"
    "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw | SpellDescription$ x\n"
    "SVar:DBDraw:DB$ Draw | Defined$ TargetedController | ConditionDefined$ Targeted | ConditionPresent$ "
    "Card.!attacking\n"
    "Oracle:Destroy target creature. If it wasn't attacking, its controller draws a card.\n";

const char *kFallersFaithful =
    "Name:Faller's Faithful\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:3/1\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDestroy | "
    "TriggerDescription$ x\n"
    "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ 2 | Defined$ TargetedController | ConditionDefined$ Targeted | "
    "ConditionPresent$ Card.!wasDealtDamageThisTurn\n"
    "Oracle:x\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test End", "Test Faithful", "Test Exile", "Test Rock", "Test Tyrant", "Test Wall", "Test Keeper"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Page", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_591Test : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        server.library.addTokenScript("wu_2_2_detective_test",
                                      "Name:Detective Token\nManaCost:no cost\nTypes:Creature Detective\nPT:2/2\n");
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Puts @p names on top of @p player's library, the first one topmost.
    static void stackTop(Server_Player *player, QStringList names)
    {
        while (!names.isEmpty()) {
            Server_Card *card = put(player, names.takeLast(), ZoneNames::EXILE);
            ASSERT_NE(card, nullptr);
            moveOne(player, card, ZoneNames::EXILE, ZoneNames::DECK);
        }
    }

    /// Makes @p names the whole hand of @p player.
    static void setHand(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            moveOne(player, hand->getCards().first(), ZoneNames::HAND, ZoneNames::DECK);
        }
        for (const QString &name : names) {
            ASSERT_NE(put(player, name, ZoneNames::HAND), nullptr);
        }
    }

    static int count(Server_Player *player, const char *in, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, in)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static QStringList topOf(Server_Player *player, int n)
    {
        QStringList names;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards().mid(0, n)) {
            names.append(card->getName());
        }
        return names;
    }

    /// The reasons of the CARD_PARTIALLY_RESOLVED notices in @p ges.
    static QStringList partialReasons(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                reasons.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return reasons;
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static void moveOne(Server_Player *player, Server_Card *card, const char *from, const char *to, int x = 0)
    {
        Server_CardZone *source = zone(player, from);
        // A card in a hidden zone is named by its index there; anywhere else by its id.
        const int id = qstrcmp(from, ZoneNames::DECK) == 0 ? int(source->getCards().indexOf(card)) : card->getId();
        CardToMove move;
        move.set_card_id(id);
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, source, {&move}, zone(player, to), x, 0), Response::RespOk);
    }

    static QString scriptOf(const char *key)
    {
        for (const auto &[path, text] : kScripts) {
            if (qstrcmp(path, key) == 0) {
                return QString::fromLatin1(text);
            }
        }
        return {};
    }

    /// Answers the open between-passes question: option 0 is Yes, option 1 is No.
    void answerRepeat(Server_Player *player, bool yes)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the loop should ask between passes";
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
        GameEventStorage ges;
        ASSERT_EQ(answer(player, game->getPendingResolve()->promptId, {yes ? 0u : 1u}, ges), Response::RespOk);
    }

    /// Plays @p name from hand, as a player does, so its enters trigger is offered.
    static Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        return resolve(players[0], spell, ges);
    }

    void aim(Server_Card *spell, Server_Card *target, Server_Player *owner)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(owner->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        ResponseContainer arc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, ges), Response::RespOk);
    }
};

QStringList afterReasons(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    QStringList out;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        out += support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            out += ability.reasons;
        }
    }
    return out;
}

TEST(T8_591Support, TargetFactsGatesAreNoLongerRefused)
{
    for (const char *text : {kProphesiedEnd, kFallersFaithful}) {
        const QStringList reasons = afterReasons(text);
        for (const QString &reason : reasons) {
            EXPECT_FALSE(reason.startsWith(QStringLiteral("condition:after-"))) << reason.toStdString();
        }
    }
}

TEST_F(T8_591Test, AnEndedNonAttackerLetsItsControllerDraw)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test End", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    aim(spell, bear, players[1]);
    const int before = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[1]), before + 1) << "it was not attacking, so its controller draws";
}

TEST_F(T8_591Test, AnEndedAttackerDrawsNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setAttacking(true);
    Server_Card *spell = put(players[0], "Test End", ZoneNames::STACK);
    aim(spell, bear, players[1]);
    const int before = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[1]), before) << "it was attacking when it died: no card";
}

TEST_F(T8_591Test, ExiledTargetIsJudgedByWhoControlledIt)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Exile", ZoneNames::STACK);
    ASSERT_NE(mine, nullptr);
    aim(spell, mine, players[0]);
    const int before = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[0]), before + 1) << "the caster controlled it as it left";
}

TEST_F(T8_591Test, UpToOneTargetDestroyedDrawsForItsControllerAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Faithful", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    aim(spell, bear, players[1]);
    const int before = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
    EXPECT_EQ(handSize(players[1]), before + 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[1]), before);
}

TEST_F(T8_591Test, UpToOneWithNoTargetDrawsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Faithful", ZoneNames::STACK);
    const int mine = handSize(players[0]);
    const int theirs = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
    EXPECT_EQ(handSize(players[0]), mine);
    EXPECT_EQ(handSize(players[1]), theirs);
}

TEST_F(T8_591Test, AnIndestructibleTargetIsReadWhereItStands)
{
    startGame();
    Server_Card *rock = put(players[1], "Test Rock");
    Server_Card *spell = put(players[0], "Test End", ZoneNames::STACK);
    ASSERT_NE(rock, nullptr);
    aim(spell, rock, players[1]);
    const int before = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Rock"), 1);
    EXPECT_EQ(handSize(players[1]), before + 1);
}

TEST(T8_591Support, AChangeToTheTargetBeforeItMovesStaysManual)
{
    const QStringList reasons = afterReasons(
        "Name:Test Stale\nManaCost:B\nTypes:Instant\n"
        "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBKill\n"
        "SVar:DBKill:DB$ Destroy | Defined$ Targeted | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Card.!wasDealtDamageThisTurn\n");
    EXPECT_FALSE(reasons.filter(QStringLiteral("condition:after-")).isEmpty()) << reasons.join(' ').toStdString();
}

TEST_F(T8_591Test, KeeperReturnsYourOwnAndGivesAnotherPlayerADetective)
{
    startGame();
    const auto detectives = [](Server_Player *player) {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("wu_2_2_detective_test") ? 1 : 0;
        }
        return n;
    };
    for (Server_Player *owner : {players[0], players[1]}) {
        const bool mine = owner == players[0];
        Server_Card *bear = put(owner, "Test Bear");
        ASSERT_NE(bear, nullptr);
        const int bears = count(owner, ZoneNames::TABLE, "Test Bear");
        const int exiled = count(owner, ZoneNames::EXILE, "Test Bear");
        ASSERT_NE(enter(players[0], "Test Keeper"), nullptr);
        Server_Card *offer = offerOn(players[0]);
        ASSERT_NE(offer, nullptr);
        aim(offer, bear, owner);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
        EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
        EXPECT_EQ(count(owner, ZoneNames::TABLE, "Test Bear"), mine ? bears : bears - 1);
        EXPECT_EQ(count(owner, ZoneNames::EXILE, "Test Bear"), mine ? exiled : exiled + 1);
        EXPECT_EQ(detectives(owner), mine ? 0 : 1);
    }
}

TEST_F(T8_591Test, ExcessDamageTransformsThroughTheRememberedNumber)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *tyrant = enter(players[0], "Test Tyrant");
    ASSERT_NE(tyrant, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    aim(offer, bear, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
    EXPECT_EQ(tyrant->getActiveFace(), "Test Tank");
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_NE(tyrant->getActiveFace(), "Test Tank");
}

TEST_F(T8_591Test, NoExcessDamageLeavesTheFrontFace)
{
    startGame();
    Server_Card *wall = put(players[1], "Test Wall");
    ASSERT_NE(wall, nullptr);
    Server_Card *tyrant = enter(players[0], "Test Tyrant");
    ASSERT_NE(tyrant, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    aim(offer, wall, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_NE(tyrant->getActiveFace(), "Test Tank");
}

} // namespace
