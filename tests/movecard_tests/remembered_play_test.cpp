/** @file remembered_play_test.cpp
 *  @brief REMEMBERED-PLAY: a Play with a Valid$ that reads no remembering picks from the caster's own ValidZone$
 *         (Baral's Expertise: cast a spell with mana value 4 or less from your hand), with undo and automation off.
 *         Real Forge scripts when FORGE_CARDSFOLDER is set, plus made-up hand cards.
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

// The global `RNG_Abstract *rng` comes from movecard_rng.cpp (this test is in the grouped suite).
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
    {"three_drop", "Name:Test Three Drop\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"five_drop", "Name:Test Five Drop\nManaCost:4 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gy_replay", "Name:Test Replay\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ Play | TgtZone$ Graveyard | WithoutManaCost$ True | ValidTgts$ Instant,Sorcery | "
                  "ValidSA$ Spell | Optional$ True | ReplaceGraveyard$ Exile\n"},
    {"exile_replay", "Name:Test Exile Replay\nManaCost:U\nTypes:Sorcery\n"
                     "A:SP$ Play | TgtZone$ Exile | ValidTgts$ Card | ValidSA$ Spell | Optional$ True\n"},
    {"hand_replay", "Name:Test Hand Replay\nManaCost:U\nTypes:Sorcery\n"
                    "A:SP$ Play | TgtZone$ Hand | ValidTgts$ Card | ValidSA$ Spell\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // PLAY-REMEMBER: casts a cheap spell from hand; "if you didn't" (nothing remembered) draws instead.
    {"remember_play", "Name:Test Remember Play\nManaCost:U\nTypes:Sorcery\n"
                      "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell.cmcLE3 | "
                      "WithoutManaCost$ True | Optional$ True | RememberPlayed$ True | SubAbility$ DBDraw\n"
                      "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                      "ConditionCompare$ EQ0 | SubAbility$ DBCleanup\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

QString readScript(const char *rel)
{
    QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Baral's Expertise", "Test Remember Play", "Test Replay", "Test Replay", "Test Exile Replay",
          "Test Hand Replay", "Test Three Drop", "Test Three Drop", "Test Five Drop", "Test Bear"}) {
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

bool faceSupported(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    for (const rules::AbilitySupport &a : support.abilities) {
        if (!a.supported) {
            ADD_FAILURE() << a.reasons.join(QLatin1Char(',')).toStdString();
            return false;
        }
    }
    return !support.vetoed;
}

class RememberedPlayTest : public ::testing::Test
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
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addScript("b/barals_expertise.txt", readScript("b/barals_expertise.txt"));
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

    static void drawArrow(Server_Player *caster,
                          const Server_Card *from,
                          Server_Player *targetPlayer,
                          const Server_Card *targetCard,
                          const char *targetZone = ZoneNames::TABLE)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone);
        cmd.set_target_card_id(targetCard->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

    /// Puts Baral's Expertise on the stack with Three Drop, Five Drop and a Forest in hand (nothing else there).
    Server_Card *setUpExpertise()
    {
        Server_Player *me = players[0];
        Server_CardZone *hand = me->getZones().value(ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            EXPECT_EQ(me->moveCard(ges, hand, {&move}, me->getZones().value(ZoneNames::DECK), 0, 0), Response::RespOk);
        }
        moveFromDeck(me, "Test Three Drop", ZoneNames::HAND);
        moveFromDeck(me, "Test Five Drop", ZoneNames::HAND);
        moveFromDeck(me, "Forest", ZoneNames::HAND);
        return moveFromDeck(me, "Baral's Expertise", ZoneNames::STACK);
    }
};

TEST(RememberedPlaySupport, ZonePoolPlayIsSupported)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    // The Expertise family: a hand pool with a literal mana value cap.
    for (const char *rel : {"b/barals_expertise.txt", "k/kari_zevs_expertise.txt", "s/srams_expertise.txt"}) {
        EXPECT_TRUE(faceSupported(readScript(rel))) << rel;
    }
    // A Remember chain (RememberMilled$ then Valid$ Card.IsRemembered) keeps its remembered path.
    EXPECT_TRUE(faceSupported(readScript("j/jaces_mindseeker.txt")));
    // A library pool stays manual.
    const rules::CardScript library =
        rules::CardScript::parse("Name:Test Library Pool\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Library | ValidSA$ Spell | "
                                 "WithoutManaCost$ True | Optional$ True\n");
    EXPECT_FALSE(rules::checkSupport(library.faces.first()).abilities.first().supported);
    // A pool that could reach another player's hand stays manual.
    const rules::CardScript anyHand = rules::CardScript::parse(
        "Name:Test Any Hand\nManaCost:U\nTypes:Sorcery\n"
        "A:SP$ Play | Valid$ Card | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True | Optional$ True\n");
    EXPECT_FALSE(rules::checkSupport(anyHand.faces.first()).abilities.first().supported);
}

TEST_F(RememberedPlayTest, BaralsExpertiseCastsTheCheapSpellFromHandAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *expertise = setUpExpertise();
    ASSERT_NE(expertise, nullptr);
    // The bounce half targets the opponent's creature, so it lands in their hand, not in the caster's pool.
    Server_Player *opponent = players[1];
    Server_Card *bear = moveFromDeck(opponent, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    drawArrow(me, expertise, opponent, bear);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, expertise, ges), Response::RespOk);
    // Optional$ True: "Yes" to cast. Only Test Three Drop fits (mana value 3; the five-drop and the land don't).
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);

    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Test Five Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Forest"));
    EXPECT_FALSE(inZone(me, ZoneNames::HAND, "Test Three Drop"));
    EXPECT_TRUE(inZone(opponent, ZoneNames::HAND, "Test Bear"));

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Baral's Expertise"));
    EXPECT_TRUE(inZone(opponent, ZoneNames::TABLE, "Test Bear"));
}

TEST(RememberedPlaySupport, TargetedPlayZones)
{
    const auto linkReasons = [](const char *tail) {
        return rules::checkAbilityLink(
            rules::ScriptAbility::parse(QStringLiteral("SP$ Play | ") + QString::fromLatin1(tail)));
    };
    EXPECT_TRUE(linkReasons("TgtZone$ Graveyard | ValidTgts$ Instant.YouOwn,Sorcery.YouOwn | ValidSA$ Spell | "
                            "WithoutManaCost$ True | Optional$ True | ReplaceGraveyard$ Exile")
                    .isEmpty());
    EXPECT_TRUE(linkReasons("TgtZone$ Graveyard | ValidTgts$ Instant,Sorcery | ValidSA$ Spell").isEmpty());
    EXPECT_TRUE(linkReasons("TgtZone$ Exile | ValidTgts$ Card | ValidSA$ Spell | Optional$ True").isEmpty());

    EXPECT_TRUE(
        linkReasons("TgtZone$ Hand | ValidTgts$ Card | ValidSA$ Spell").contains(QStringLiteral("param:Play.TgtZone")));
    EXPECT_TRUE(linkReasons("TgtZone$ Library | ValidTgts$ Card.YouOwn | ValidSA$ Spell")
                    .contains(QStringLiteral("param:Play.TgtZone")));
    EXPECT_TRUE(linkReasons("ValidTgts$ Card.YouOwn | ValidSA$ Spell").contains(QStringLiteral("param:Play.TgtZone")));
    EXPECT_TRUE(linkReasons("TgtZone$ Graveyard | ValidTgts$ Card.YouOwn | CopyCard$ True | WithoutManaCost$ True")
                    .contains(QStringLiteral("param:Play.ValidTgts")));
}

TEST_F(RememberedPlayTest, TargetedGraveyardCastAndUndoAndReplaceExile)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *replay = moveFromDeck(me, "Test Replay", ZoneNames::STACK);
    Server_Card *victim = moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    ASSERT_NE(replay, nullptr);
    ASSERT_NE(victim, nullptr);
    drawArrow(me, replay, me, victim, ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, replay, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::GRAVE, "Test Three Drop"));

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::GRAVE, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));

    // Cast again and resolve the cast spell: ReplaceGraveyard$ Exile sends it to exile instead of graveyard.
    Server_Card *replay2 = moveFromDeck(me, "Test Replay", ZoneNames::STACK);
    ASSERT_NE(replay2, nullptr);
    drawArrow(me, replay2, me, victim, ZoneNames::GRAVE);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(me, replay2, ges2), Response::RespOk);
    const Event_PromptRequest req2 = promptRequestOf(ges2);
    ASSERT_TRUE(req2.has_prompt());
    GameEventStorage answerGes2;
    ASSERT_EQ(answerPrompt(me, req2.prompt().prompt_id(), 0, answerGes2), Response::RespOk);
    ASSERT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    GameEventStorage castGes;
    ASSERT_EQ(resolveCard(me, victim, castGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::GRAVE, "Test Three Drop"));
}

TEST_F(RememberedPlayTest, TargetedOpponentGraveyardExileAndHandRefusal)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Player *opponent = players[1];

    // Cast from opponent's graveyard and undo back into opponent's graveyard.
    Server_Card *replay = moveFromDeck(me, "Test Replay", ZoneNames::STACK);
    Server_Card *oppSpell = moveFromDeck(opponent, "Test Three Drop", ZoneNames::GRAVE);
    ASSERT_NE(replay, nullptr);
    ASSERT_NE(oppSpell, nullptr);
    drawArrow(me, replay, opponent, oppSpell, ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, replay, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_FALSE(inZone(opponent, ZoneNames::GRAVE, "Test Three Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(opponent, ZoneNames::GRAVE, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));

    // Cast from opponent's exile and undo back into opponent's exile.
    Server_Card *exileReplay = moveFromDeck(me, "Test Exile Replay", ZoneNames::STACK);
    Server_Card *oppExiled = moveFromDeck(opponent, "Test Five Drop", ZoneNames::EXILE);
    ASSERT_NE(exileReplay, nullptr);
    ASSERT_NE(oppExiled, nullptr);
    drawArrow(me, exileReplay, opponent, oppExiled, ZoneNames::EXILE);
    GameEventStorage gesExile;
    ASSERT_EQ(resolveCard(me, exileReplay, gesExile), Response::RespOk);
    const Event_PromptRequest reqExile = promptRequestOf(gesExile);
    ASSERT_TRUE(reqExile.has_prompt());
    GameEventStorage answerExile;
    ASSERT_EQ(answerPrompt(me, reqExile.prompt().prompt_id(), 0, answerExile), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Five Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(opponent, ZoneNames::EXILE, "Test Five Drop"));

    // TgtZone$ Hand stays manual: arrow legality rejects targeting hand, and nothing moves.
    Server_Card *handReplay = moveFromDeck(me, "Test Hand Replay", ZoneNames::STACK);
    Server_Card *bear = moveFromDeck(me, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(handReplay, nullptr);
    ASSERT_NE(bear, nullptr);
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(me->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(handReplay->getId());
        cmd.set_target_player_id(me->getPlayerId());
        cmd.set_target_zone(ZoneNames::HAND);
        cmd.set_target_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_NE(me->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Test Bear"));
}

TEST_F(RememberedPlayTest, AutomationOffCastsNothing)
{
    startGame(false);
    Server_Player *me = players[0];
    Server_Card *expertise = setUpExpertise();
    ASSERT_NE(expertise, nullptr);
    GameEventStorage ges;
    resolveCard(me, expertise, ges);
    EXPECT_FALSE(promptRequestOf(ges).has_prompt());
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
}

} // namespace

TEST(RememberedPlaySupport, RememberPlayedForms)
{
    const auto linkReasons = [](const char *tail) {
        return rules::checkAbilityLink(
            rules::ScriptAbility::parse(QStringLiteral("SP$ Play | ") + QString::fromLatin1(tail)));
    };
    EXPECT_TRUE(linkReasons("Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | RememberPlayed$ True").isEmpty());
    EXPECT_TRUE(linkReasons("TgtZone$ Graveyard | ValidTgts$ Instant.YouCtrl | ValidSA$ Spell | RememberPlayed$ True")
                    .isEmpty());
    // A Remembered pool would stay in the list, and a copy does not exist yet while the chain is planned.
    EXPECT_TRUE(linkReasons("Defined$ Remembered | RememberPlayed$ True")
                    .contains(QStringLiteral("param:Play.RememberPlayed")));
    EXPECT_TRUE(linkReasons("Valid$ Card.IsRemembered | RememberPlayed$ True")
                    .contains(QStringLiteral("param:Play.RememberPlayed")));
    EXPECT_TRUE(linkReasons("Valid$ Card.YouOwn | ValidZone$ Exile | CopyCard$ True | WithoutManaCost$ True | "
                            "RememberPlayed$ True")
                    .contains(QStringLiteral("param:Play.RememberPlayed")));
    EXPECT_TRUE(linkReasons("Valid$ Card.YouOwn | ValidZone$ Hand | RememberPlayed$ False")
                    .contains(QStringLiteral("param:Play.RememberPlayed")));
}

TEST_F(RememberedPlayTest, RememberPlayedGatesTheFollowUpAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_CardZone *hand = me->getZones().value(ZoneNames::HAND);
    while (!hand->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(me->moveCard(ges, hand, {&move}, me->getZones().value(ZoneNames::DECK), 0, 0), Response::RespOk);
    }
    moveFromDeck(me, "Test Three Drop", ZoneNames::HAND);
    Server_Card *spell = moveFromDeck(me, "Test Remember Play", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(faceSupported(QStringLiteral("Name:Test Remember Play\nManaCost:U\nTypes:Sorcery\n"
                                             "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | "
                                             "ValidSA$ Spell.cmcLE3 | WithoutManaCost$ True | Optional$ True | "
                                             "RememberPlayed$ True | SubAbility$ DBDraw\n"
                                             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | "
                                             "ConditionPresent$ Card | ConditionCompare$ EQ0 | SubAbility$ DBCleanup\n"
                                             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")));

    // Cast it: the remembered card makes the "if you didn't" draw skip.
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, spell, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_EQ(hand->getCards().size(), 0);

    // Undo is one unit: the card is back in hand and nothing was drawn.
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Test Three Drop"));
    EXPECT_EQ(hand->getCards().size(), 1);

    // Decline: nothing remembered, so the follow-up draw runs.
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(me, spell, ges2), Response::RespOk);
    const Event_PromptRequest req2 = promptRequestOf(ges2);
    ASSERT_TRUE(req2.has_prompt());
    GameEventStorage answerGes2;
    ASSERT_EQ(answerPrompt(me, req2.prompt().prompt_id(), 1, answerGes2), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::HAND, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_EQ(hand->getCards().size(), 2);
}
