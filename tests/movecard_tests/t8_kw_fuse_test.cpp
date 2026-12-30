/** @file t8_kw_fuse_test.cpp
 *  @brief KW-FUSE (CR 702.102): a split card with Fuse is cast from hand as the whole card, paying both halves' costs
 * and resolving the left half then the right half. Scripts are made-up cards.
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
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
    {"fire", "Name:Test Fire\nManaCost:R\nTypes:Sorcery\nK:Fuse\n"
             "A:SP$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ gain 3.\n"
             "AlternateMode:Split\n\nALTERNATE\n\n"
             "Name:Test Ice\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ GainLife | Defined$ You | LifeAmount$ 5 | SpellDescription$ gain 5.\n"},
    {"clash",
     "Name:Test Clash\nManaCost:R\nTypes:Sorcery\nK:Fuse\n"
     "A:SP$ GainLife | Defined$ You | LifeAmount$ X | SpellDescription$ gain X.\nSVar:X:Count$xPaid\n"
     "AlternateMode:Split\n\nALTERNATE\n\n"
     "Name:Test Collide\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ GainLife | Defined$ You | LifeAmount$ X | SpellDescription$ gain X.\nSVar:X:Count$Valid Creature\n"},
    {"toil", "Name:Test Toil\nManaCost:R\nTypes:Sorcery\nK:Fuse\n"
             "A:SP$ Draw | Defined$ You | NumCards$ 2 | SpellDescription$ draw 2.\n"
             "AlternateMode:Split\n\nALTERNATE\n\n"
             "Name:Test Trouble\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ LoseLife | Defined$ You | LifeAmount$ X | SpellDescription$ lose life per card in hand.\n"
             "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"beck", "Name:Test Beck\nManaCost:G\nTypes:Sorcery\nK:Fuse\n"
             "A:SP$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ gain 1.\n"
             "SVar:BeckTrig:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
             "Execute$ BeckGain | TriggerDescription$ gain 1.\n"
             "SVar:BeckGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
             "AlternateMode:Split\n\nALTERNATE\n\n"
             "Name:Test Call\nManaCost:W\nTypes:Sorcery\n"
             "A:SP$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ gain 1.\n"},
    {"plain", "Name:Test Plain\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ gain 3.\n"
              "AlternateMode:Split\n\nALTERNATE\n\n"
              "Name:Test Other\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ GainLife | Defined$ You | LifeAmount$ 5 | SpellDescription$ gain 5.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Fire // Test Ice", "main");
    }
    deck.addCard("Test Clash // Test Collide", "main");
    deck.addCard("Test Plain // Test Other", "main");
    deck.addCard("Test Toil // Test Trouble", "main");
    deck.addCard("Test Beck // Test Call", "main");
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

class T8KwFuseTest : public ::testing::Test
{
public:
    Response::ResponseCode resolveSpell(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        return resolve(player, card, ges);
    }
    int lifeNow(Server_Player *player)
    {
        return lifeOf(player);
    }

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

TEST(T8KwFuseSpec, BareFuseIsSupportedAndTheTableReadsIt)
{
    const rules::AltCastSpec fuse = rules::AltCastSpec::parse(QStringLiteral("Fuse"));
    EXPECT_EQ(fuse.kind, rules::AltCastSpec::Fuse);
    EXPECT_TRUE(fuse.isSupported());
    EXPECT_FALSE(rules::AltCastSpec::parse(QStringLiteral("Fuse:1")).isSupported());
}

TEST(T8KwFuseSpec, FusedFaceAddsTheCostsAndChainsTheRightHalfAfterTheLeft)
{
    rules::CardScriptLibrary library;
    for (const auto &[path, text] : kScripts) {
        library.addScript(path, text);
    }
    const auto fire = library.find(QStringLiteral("Test Fire // Test Ice"));
    ASSERT_TRUE(fire);
    const auto fused = rules::fusedFaceOf(*fire.script);
    ASSERT_TRUE(fused.has_value());
    EXPECT_EQ(fused->manaCost, QStringLiteral("R B"));
    EXPECT_EQ(fused->name, QStringLiteral("Test Fire // Test Ice"));
    ASSERT_FALSE(fused->abilities.isEmpty());
    EXPECT_EQ(fused->abilities[0].param(QStringLiteral("SubAbility")), QStringLiteral("FuseRightHalf"));

    const auto plain = library.find(QStringLiteral("Test Plain // Test Other"));
    ASSERT_TRUE(plain);
    EXPECT_FALSE(rules::fusedFaceOf(*plain.script).has_value()); // no Fuse
    const auto clash = library.find(QStringLiteral("Test Clash // Test Collide"));
    ASSERT_TRUE(clash);
    QString why;
    EXPECT_FALSE(rules::fusedFaceOf(*clash.script, &why).has_value()); // X means two things
    EXPECT_FALSE(why.isEmpty());
}

TEST_F(T8KwFuseTest, BothHalvesCastFromHandPayBothCostsAndResolveBoth)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Fire // Test Ice"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Test Fire // Test Ice");
    ASSERT_NE(spell, nullptr);
    addPool("r", 1);
    addPool("b", 1);
    const int before = lifeOf(players[0]);
    ASSERT_EQ(pay(players[0], spell, 1, 1), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before + 3 + 5);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(T8KwFuseTest, OneHalfStillCastsAlone)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Fire // Test Ice"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Test Ice");
    ASSERT_NE(spell, nullptr);
    addPool("b", 1);
    const int before = lifeOf(players[0]);
    ASSERT_EQ(pay(players[0], spell, 1, 0), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before + 5);
}

/// Not a fused cast, so the whole name is no face: the server does not run it (it is resolved by hand).
void expectNotRunAsBothHalves(T8KwFuseTest &t, Server_Player *player, Server_Card *spell, int lifeBefore)
{
    GameEventStorage ges;
    EXPECT_EQ(t.resolveSpell(player, spell, ges), Response::RespContextError);
    EXPECT_EQ(t.lifeNow(player), lifeBefore);
}

TEST_F(T8KwFuseTest, FusedCastFromTheGraveyardDoesNotRunBothHalves)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Fire // Test Ice"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Test Fire // Test Ice");
    ASSERT_NE(spell, nullptr);
    expectNotRunAsBothHalves(*this, players[0], spell, lifeOf(players[0]));
}

TEST_F(T8KwFuseTest, ACardWithoutFuseIsNotRunAsBothHalves)
{
    startGame();
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Plain // Test Other"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, "Test Plain // Test Other");
    ASSERT_NE(spell, nullptr);
    expectNotRunAsBothHalves(*this, players[0], spell, lifeOf(players[0]));
}

const QString kWhole = QStringLiteral("Test Fire // Test Ice");

TEST_F(T8KwFuseTest, TheFusedFaceIsKeptByACopyAnOfferAndAHandCostPreview)
{
    startGame();
    // Hand cost preview: the active face alone names the whole card (no face name in the command).
    Server_Card *card = moveTo(players[0], kWhole, ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    card->setActiveFace(kWhole);
    auto choice = serverrules::chooseFace(server.library, card);
    ASSERT_TRUE(choice);
    EXPECT_EQ(choice.script->faces[choice.face].name, kWhole);
    card->setActiveFace(QString());
    choice = serverrules::chooseFace(server.library, card);
    EXPECT_FALSE(choice); // a split card with no face named is ambiguous: not fused without the whole name

    // A spell copy or offered token is on the stack with the fused active face and no cast-from zone (707.10).
    Server_Card *spell = castAs(players[0], card, "Test Fire // Test Ice");
    ASSERT_NE(spell, nullptr);
    spell->setCastInfo(QString(), 0);
    spell->setDestroyOnZoneChange(true); // a spell copy is a token
    choice = serverrules::chooseFace(server.library, spell);
    ASSERT_TRUE(choice);
    EXPECT_EQ(choice.script->faces[choice.face].name, kWhole);
}

TEST_F(T8KwFuseTest, AnEffectEntryOfAFusedSpellFindsTheFusedFace)
{
    startGame();
    Server_Card *card = moveTo(players[0], kWhole, ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    const auto lookup = server.library.find(kWhole);
    ASSERT_TRUE(lookup);
    EffectStatic entry;
    entry.faceScript = kWhole;
    entry.faceName = kWhole;
    const rules::CardFace *face = serverrules::entryFaceOf(server.library, card, entry);
    ASSERT_NE(face, nullptr);
    EXPECT_EQ(face->name, kWhole);
    EXPECT_EQ(face->manaCost, QStringLiteral("R B"));
}

TEST_F(T8KwFuseTest, ASpellCopyOfAFusedSpellResolvesBothHalves)
{
    startGame();
    Server_Card *card = moveTo(players[0], kWhole, ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, kWhole.toStdString().c_str());
    ASSERT_NE(spell, nullptr);
    spell->setCastInfo(QString(), 0); // a copy was not cast from anywhere
    spell->setDestroyOnZoneChange(true);
    const int before = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before + 3 + 5);
}

TEST_F(T8KwFuseTest, TroubleCountsTheTwoCardsToilJustDrewForTheSamePlayer)
{
    startGame();
    const QString whole = QStringLiteral("Test Toil // Test Trouble");
    Server_Card *card = moveTo(players[0], whole, ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castAs(players[0], card, whole.toStdString().c_str());
    ASSERT_NE(spell, nullptr);
    addPool("r", 1);
    addPool("b", 1);
    ASSERT_EQ(pay(players[0], spell, 1, 1), Response::RespOk);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int lifeBefore = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const int handAfter = zone(players[0], ZoneNames::HAND)->getCards().size();
    EXPECT_EQ(handAfter, handBefore + 2);
    EXPECT_EQ(lifeOf(players[0]), lifeBefore - handAfter); // left resolved first: Trouble saw the drawn cards
}

} // namespace

TEST_F(T8KwFuseTest, AFusedSpellsTriggerOfferKeepsTheWholeCardNameAfterTheCardLeftTheStack)
{
    startGame();
    const QString whole = QStringLiteral("Test Beck // Test Call");
    Server_Card *card = moveTo(players[0], whole, ZoneNames::GRAVE); // off the stack: no active face any more
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(card->getActiveFace().isEmpty());
    EffectStatic entry;
    entry.controllerId = players[0]->getPlayerId();
    entry.sourcePlayerId = players[0]->getPlayerId();
    entry.sourceCardId = card->getId();
    entry.sourceName = whole;
    entry.faceScript = whole;
    entry.faceName = whole;
    entry.triggers = {QStringLiteral("BeckTrig")};
    entry.armed = true;
    game->addEffectStatic(entry);
    const auto sources = serverrules::effectTriggerSources(game, server.library);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources[0].sourceActiveFace, whole);
}
