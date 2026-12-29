/** @file t8_502_cast_copies_remembered_foretell_granted_in_han_test.cpp
 *  @brief t8-502: a Play that copies and casts a card remembers the copy it cast, and a Foretell a static grants to
 *         cards in hand is read when one is foretold and priced later, after the grant is gone. Scripts are made-up
 *         cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

// Dream Devourer / Edgin, Larcenous Lutenist: every nonland card in your hand without foretell has foretell, for
// its mana cost reduced by {2}.
const char *kDevourer = "Name:Test Devourer\nManaCost:1 B\nTypes:Creature Demon\nPT:0/3\n"
                        "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn+withoutForetell | AffectedZone$ Hand | "
                        "AddKeyword$ Foretell | Description$ Each nonland card in your hand without foretell has "
                        "foretell.\n";

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"devourer", kDevourer},
    {"plain3g", "Name:Test Plain Three\nManaCost:3 G\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"cheap", "Name:Test Cheap Spell\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"printed", "Name:Test Printed Foreteller\nManaCost:2 R R\nTypes:Instant\nK:Foretell:R\n"
                "A:SP$ GainLife | Cost$ 2 R R | Defined$ You | LifeAmount$ 2\n"},
    // Kaervek, the Punisher: copy a card in exile and cast the copy; "if you do, you lose 2 life".
    {"exile_copy", "Name:Test Exile Copy\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Exile | CopyCard$ True | ValidSA$ Spell | "
                   "Optional$ True | RememberPlayed$ True | SubAbility$ DBLoseLife\n"
                   "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 2 | ConditionDefined$ Remembered | "
                   "ConditionPresent$ Card | SubAbility$ DBCleanup\n"
                   "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Spellweaver Volute: the follow-up's SVar reads Remembered$Amount, so it needs the cast copy.
    {"gate_copy", "Name:Test Gate Copy\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Exile | CopyCard$ True | ValidSA$ Spell | "
                  "Optional$ True | RememberPlayed$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
                  "SVar:X:Remembered$Amount\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"three_drop", "Name:Test Three Drop\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Devourer", "Test Plain Three", "Test Plain Three", "Test Plain Three",
                             "Test Printed Foreteller", "Test Exile Copy", "Test Exile Copy", "Test Gate Copy",
                             "Test Gate Copy", "Test Three Drop", "Test Three Drop", "Test Cheap Spell"}) {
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

QString noticeText(const GameEventStorage &ges)
{
    QStringList out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            out << QStringLiteral("%1: %2").arg(notice.notice_type()).arg(QString::fromStdString(notice.reason()));
        }
    }
    return out.join(QStringLiteral(" | "));
}

class T8_502Test : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p dest and returns it.
    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const char *dest)
    {
        for (const char *fromName : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *from = zone(player, fromName);
            Server_CardZone *to = zone(player, dest);
            if (from == to) {
                continue;
            }
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(fromName, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, from, {&move}, to, to->getCards().size(), 0), Response::RespOk);
                    return to->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from one zone of player 0 to another, face up or down. A face-down hand -> exile move uses the
    /// explicit Foretell intent.
    Server_Card *move(Server_Card *card, const char *from, const char *to, bool faceDown)
    {
        if (qstrcmp(from, ZoneNames::HAND) == 0 && qstrcmp(to, ZoneNames::EXILE) == 0 && faceDown) {
            Command_MoveCard cmd;
            cmd.set_start_player_id(players[0]->getPlayerId());
            cmd.set_start_zone(ZoneNames::HAND);
            cmd.set_target_player_id(players[0]->getPlayerId());
            cmd.set_target_zone(ZoneNames::EXILE);
            cmd.set_x(0);
            cmd.set_y(0);
            cmd.set_intent(Command_MoveCard::INTENT_FORETELL);
            auto *m = cmd.mutable_cards_to_move()->add_card();
            m->set_card_id(card->getId());
            m->set_face_down(true);
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
            return zone(players[0], to)->getCards().isEmpty() ? nullptr : zone(players[0], to)->getCards().last();
        }
        CardToMove m;
        m.set_card_id(card->getId());
        m.set_face_down(faceDown);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&m}, zone(players[0], to), 0, 0),
                  Response::RespOk);
        return zone(players[0], to)->getCards().isEmpty() ? nullptr : zone(players[0], to)->getCards().last();
    }

    static void setPool(Server_Player *player, const char *name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    /// Puts @p name on the battlefield and returns the permanent.
    Server_Card *putOnBattlefield(const QString &name)
    {
        return moveFromDeck(players[0], name, ZoneNames::TABLE);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response_PayCost preview(Server_Card *spell, Response::ResponseCode *code = nullptr)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode result = players[0]->cmdPayCost(pay, rc, ges);
        if (code) {
            *code = result;
        } else {
            EXPECT_EQ(result, Response::RespOk);
        }
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? *re : Response_PayCost();
    }

    static bool hasIssue(const Response_PayCost &re, const char *text)
    {
        for (const std::string &issue : re.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }

    /// The copy of a spell on the stack: the token card that ceases to exist when it leaves.
    static Server_Card *copyOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }
};

// --- rules level: the grant and the RememberPlayed copy are supported ---

TEST(T8_502Support, ForetellGrantedInHandIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kDevourer));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_502Support, RememberPlayedAcceptsACastCopy)
{
    const auto reasons = [](const char *tail) {
        return rules::checkAbilityLink(
            rules::ScriptAbility::parse(QStringLiteral("SP$ Play | ") + QString::fromLatin1(tail)));
    };
    EXPECT_TRUE(reasons("Valid$ Card.YouOwn | ValidZone$ Exile | CopyCard$ True | WithoutManaCost$ True | "
                        "RememberPlayed$ True")
                    .isEmpty());
    // A Remembered pool would stay in the list: still refused.
    EXPECT_TRUE(
        reasons("Defined$ Remembered | RememberPlayed$ True").contains(QStringLiteral("param:Play.RememberPlayed")));
}

// --- the granted foretell is read, and its cost survives the grant ---

TEST_F(T8_502Test, GrantedForetellExilesFaceDownAndPaysTwo)
{
    startGame();
    ASSERT_NE(putOnBattlefield(QStringLiteral("Test Devourer")), nullptr);
    setPool(players[0], "x", 2);
    Server_Card *card = moveFromDeck(players[0], QStringLiteral("Test Plain Three"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *exiled = move(card, ZoneNames::HAND, ZoneNames::EXILE, true);
    ASSERT_NE(exiled, nullptr);
    EXPECT_TRUE(exiled->getFaceDown());
    EXPECT_EQ(exiled->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(T8_502Test, GrantedForetellCostSurvivesTheSourceLeaving)
{
    startGame();
    Server_Card *source = putOnBattlefield(QStringLiteral("Test Devourer"));
    ASSERT_NE(source, nullptr);
    setPool(players[0], "x", 2);
    Server_Card *card = moveFromDeck(players[0], QStringLiteral("Test Plain Three"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *exiled = move(card, ZoneNames::HAND, ZoneNames::EXILE, true);
    ASSERT_NE(exiled, nullptr);
    ASSERT_EQ(exiled->getForetoldEpoch(), game->getTurnEpoch());
    // The granting permanent leaves before the card is cast: the stored cost is all that is left.
    ASSERT_NE(move(source, ZoneNames::TABLE, ZoneNames::GRAVE, false), nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0); // a later turn
    Server_Card *spell = move(exiled, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    const Response_PayCost re = preview(spell);
    EXPECT_EQ(re.cost(), "1 G") << "mana cost 3 G reduced by {2}";
}

TEST_F(T8_502Test, AZeroReducedForetellCostIsStillAForetell)
{
    startGame();
    ASSERT_NE(putOnBattlefield(QStringLiteral("Test Devourer")), nullptr);
    setPool(players[0], "x", 2);
    Server_Card *card = moveFromDeck(players[0], QStringLiteral("Test Cheap Spell"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *exiled = move(card, ZoneNames::HAND, ZoneNames::EXILE, true);
    ASSERT_NE(exiled, nullptr);
    // Mana cost {1} reduced by {2} is {0}: a cost, not the absence of a grant.
    EXPECT_EQ(exiled->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_EQ(exiled->getForetoldGrantedCost(), QStringLiteral("0"));
    game->setActivePlayer(1);
    game->setActivePlayer(0); // a later turn
    Server_Card *spell = move(exiled, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    const Response_PayCost re = preview(spell);
    EXPECT_EQ(re.cost(), "0") << "priced with its granted foretell cost, not its {1} mana cost";
    EXPECT_TRUE(hasIssue(re, "Foretell cost"));
}

TEST_F(T8_502Test, GrantedForetellIsNotReadOnAnOpponentsTurn)
{
    startGame();
    ASSERT_NE(putOnBattlefield(QStringLiteral("Test Devourer")), nullptr);
    game->setActivePlayer(1);
    setPool(players[0], "x", 2);
    Server_Card *card = moveFromDeck(players[0], QStringLiteral("Test Plain Three"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Command_MoveCard cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::HAND);
    cmd.set_target_player_id(players[0]->getPlayerId());
    cmd.set_target_zone(ZoneNames::EXILE);
    cmd.set_x(0);
    cmd.set_y(0);
    cmd.set_intent(Command_MoveCard::INTENT_FORETELL);
    auto *m = cmd.mutable_cards_to_move()->add_card();
    m->set_card_id(card->getId());
    m->set_face_down(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND)) << "a refused foretell leaves it in hand";
    EXPECT_EQ(card->getForetoldEpoch(), -1); // CR 702.143a: only on your own turn
    EXPECT_EQ(totalPool(players[0]), 2);
}

TEST_F(T8_502Test, PrintedForetellKeepsItsOwnCost)
{
    startGame();
    ASSERT_NE(putOnBattlefield(QStringLiteral("Test Devourer")), nullptr);
    setPool(players[0], "x", 2);
    Server_Card *card = moveFromDeck(players[0], QStringLiteral("Test Printed Foreteller"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *exiled = move(card, ZoneNames::HAND, ZoneNames::EXILE, true);
    ASSERT_NE(exiled, nullptr);
    ASSERT_EQ(exiled->getForetoldEpoch(), game->getTurnEpoch());
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(exiled, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(preview(spell).cost(), "R") << "the printed Foretell:R, not 2 R R reduced by {2}";
}

TEST_F(T8_502Test, GrantedForetellCannotBeCastTheTurnItWasForetold)
{
    startGame();
    ASSERT_NE(putOnBattlefield(QStringLiteral("Test Devourer")), nullptr);
    setPool(players[0], "x", 2);
    Server_Card *card = moveFromDeck(players[0], QStringLiteral("Test Plain Three"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *exiled = move(card, ZoneNames::HAND, ZoneNames::EXILE, true);
    ASSERT_NE(exiled, nullptr);
    Server_Card *spell = move(exiled, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    Response::ResponseCode code = Response::RespOk;
    preview(spell, &code);
    EXPECT_NE(code, Response::RespOk);
}

// --- a copy the Play cast is remembered ---

TEST_F(T8_502Test, CastCopyIsRememberedAndGatesTheFollowUp)
{
    startGame();
    Server_Card *source = moveFromDeck(players[0], QStringLiteral("Test Exile Copy"), ZoneNames::STACK);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(moveFromDeck(players[0], QStringLiteral("Test Three Drop"), ZoneNames::EXILE), nullptr);
    const int life = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], source, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_EQ(answerPrompt(players[0], req.prompt().prompt_id(), 0, answerGes), Response::RespOk)
        << "pending=" << (pending ? pending->promptId : -1) << " notices=" << noticeText(answerGes).toStdString();

    EXPECT_NE(copyOn(players[0]), nullptr) << "the copy was cast";
    EXPECT_EQ(players[0]->getLifeTotal(), life - 2) << "the follow-up saw the remembered copy";
}

TEST_F(T8_502Test, DeclinedCopyRemembersNothing)
{
    startGame();
    Server_Card *source = moveFromDeck(players[0], QStringLiteral("Test Exile Copy"), ZoneNames::STACK);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(moveFromDeck(players[0], QStringLiteral("Test Three Drop"), ZoneNames::EXILE), nullptr);
    const int life = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], source, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(players[0], req.prompt().prompt_id(), 1, answerGes), Response::RespOk);

    EXPECT_EQ(copyOn(players[0]), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), life) << "nothing was cast, so nothing was remembered";
}

TEST_F(T8_502Test, CastCopyUndoIsOneUnit)
{
    startGame();
    Server_Card *source = moveFromDeck(players[0], QStringLiteral("Test Exile Copy"), ZoneNames::STACK);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(moveFromDeck(players[0], QStringLiteral("Test Three Drop"), ZoneNames::EXILE), nullptr);
    const int life = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], source, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(players[0], req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    ASSERT_NE(copyOn(players[0]), nullptr);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(copyOn(players[0]), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, QStringLiteral("Test Three Drop")));
}

TEST_F(T8_502Test, GateSVarSeesTheCastCopy)
{
    startGame();
    Server_Card *source = moveFromDeck(players[0], QStringLiteral("Test Gate Copy"), ZoneNames::STACK);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(moveFromDeck(players[0], QStringLiteral("Test Three Drop"), ZoneNames::EXILE), nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], source, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(players[0], req.prompt().prompt_id(), 0, answerGes), Response::RespOk);

    EXPECT_NE(copyOn(players[0]), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1)
        << "Remembered$Amount counted the cast copy";
}

TEST_F(T8_502Test, GateSVarCountsNothingWhenTheCopyIsDeclined)
{
    startGame();
    Server_Card *source = moveFromDeck(players[0], QStringLiteral("Test Gate Copy"), ZoneNames::STACK);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(moveFromDeck(players[0], QStringLiteral("Test Three Drop"), ZoneNames::EXILE), nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], source, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(players[0], req.prompt().prompt_id(), 1, answerGes), Response::RespOk);

    EXPECT_EQ(copyOn(players[0]), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

} // namespace
