<?php

declare(strict_types=1);

namespace CtuiRemote\Test;

use Phpanta\Http\Answer;
use Phpanta\Http\FormEncoding;
use Phpanta\Http\HttpMethod;
use Phpanta\Http\HttpStatusCode;
use Phpanta\Http\RequestHeader;
use Phpanta\Http\ResponseHeader;
use Phpanta\Http\ServerVariable;
use Phpanta\Test\TestRequest;
use PHPUnit\Framework\TestCase;

/**
 * The remote, asked in-process: its pages read the fake hub's snapshots, and each press sends
 * the hub exactly the command it stands for — or nothing, for anything off the allowlist.
 */
final class RemoteTest extends TestCase
{
    /** A PNG the icon shelf may copy up: 1×1, transparent. */
    private const string PNG = "\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\1\0\0\0\1\x08\x06\0\0\0\x1f\x15\xc4\x89"
        . "\0\0\0\rIDATx\x9cc\0\1\0\0\5\0\1\x0d\x0a\x2d\xb4\0\0\0\0IEND\xaeB`\x82";

    private ?FakeHub $hub = null;

    /** @var list<string> */
    private array $cleanup = [];

    protected function tearDown(): void
    {
        $this->hub?->stop();

        foreach ($this->cleanup as $file) {
            if (is_file($file)) {
                unlink($file);
            }
        }
    }

    /**
     * The page: what plays, the volume, the windows (the terminal zone first, closable only if a
     * window), the session; each form carrying the token.
     *
     * @return void
     */
    public function testThePageShowsTheDesktop(): void
    {
        $this->desktop();
        $page = self::answer(self::get('/'));
        $body = $page->body();

        self::assertSame(HttpStatusCode::Ok, $page->status());
        self::assertStringStartsWith('__Host-session=', self::cookie($page));
        self::assertStringContainsString('<strong>Song</strong>', $body);
        self::assertStringContainsString('Singer · Player', $body);
        self::assertStringContainsString('<strong>40 %</strong>', $body);
        self::assertStringContainsString('<meter min="0" max="100" value="40">', $body);
        self::assertStringContainsString('~/src', $body);
        self::assertStringContainsString('Editor &lt;b&gt;', $body);
        self::assertSame(3, substr_count($body, 'value="activate"'));
        self::assertSame(2, substr_count($body, 'value="close"'));
        self::assertStringContainsString('<input type="hidden" name="target" value="w1">', $body);
        self::assertStringContainsString('value="lock"', $body);
        self::assertStringContainsString('value="suspend"', $body);
        self::assertStringNotContainsString('poweroff', $body);
        self::assertSame(6, substr_count($body, 'name="_csrf" value="' . self::token($page) . '"'));
        self::assertSame('no-store, private', $page->header(ResponseHeader::CacheControl)?->value->render());
        self::assertStringContainsString('<button type="submit" name="action" value="previous" disabled>', $body);
    }

    /**
     * In German, for a phone that asks in German.
     *
     * @return void
     */
    public function testThePageSpeaksTheVisitorsLanguage(): void
    {
        $this->desktop();
        $body = self::answer(self::get('/')->with(RequestHeader::AcceptLanguage, 'de-DE'))->body();

        self::assertStringContainsString('<html lang="de">', $body);
        self::assertStringContainsString('Lautstärke', $body);
        self::assertStringContainsString('Sperren', $body);
    }

    /**
     * Without a supervisor: a 503 page that says so, not a fault.
     *
     * @return void
     */
    public function testNoSupervisorIsAPageThatSaysSo(): void
    {
        putenv('XDG_RUNTIME_DIR=' . sys_get_temp_dir() . '/ctui-remote-test-none');
        $page = self::answer(self::get('/'));

        self::assertSame(HttpStatusCode::ServiceUnavailable, $page->status());
        self::assertStringContainsString('ctui-wm is not answering', $page->body());
    }

    /**
     * Every press sends its command, named by what the snapshot calls it, and comes back to the
     * page with a 303.
     *
     * @return void
     */
    public function testEachPressSendsItsCommand(): void
    {
        $this->desktop();
        [$cookie, $token] = $this->arrive();

        $presses = [
            ['/media', ['action' => 'play-pause']],
            ['/media', ['action' => 'next']],
            ['/volume', ['action' => 'up']],
            ['/volume', ['action' => 'down']],
            ['/volume', ['action' => 'mute']],
            ['/session', ['action' => 'lock']],
            ['/window', ['action' => 'activate', 'target' => 'w1']],
            ['/window', ['action' => 'close', 'target' => 'w1']],
            ['/window', ['action' => 'activate', 'target' => 'terminal']],
            ['/launch', ['target' => 'org.example.Editor.desktop']],
        ];

        foreach ($presses as [$path, $fields]) {
            $answer = self::answer(self::post($path, $cookie, ['_csrf' => $token] + $fields));
            self::assertSame(HttpStatusCode::SeeOther, $answer->status(), $path);
            self::assertSame('/', $answer->header(ResponseHeader::Location)?->value->render());
        }

        self::assertSame([
            ['cmd' => 'media', 'name' => 'org.mpris.MediaPlayer2.player', 'action' => 'play-pause'],
            ['cmd' => 'media', 'name' => 'org.mpris.MediaPlayer2.player', 'action' => 'next'],
            ['cmd' => 'volume', 'action' => 'step', 'kind' => 'sink', 'key' => 'speakers', 'value' => 5, 'max' => 100],
            ['cmd' => 'volume', 'action' => 'step', 'kind' => 'sink', 'key' => 'speakers', 'value' => -5, 'max' => 100],
            ['cmd' => 'volume', 'action' => 'mute', 'kind' => 'sink', 'key' => 'speakers'],
            ['cmd' => 'session', 'action' => 'lock'],
            ['cmd' => 'window', 'action' => 'activate', 'id' => 'w1'],
            ['cmd' => 'window', 'action' => 'close', 'id' => 'w1'],
            ['cmd' => 'window', 'action' => 'activate', 'id' => 'terminal'],
            ['cmd' => 'launcher', 'action' => 'run', 'kind' => 'app', 'arg' => 'org.example.Editor.desktop'],
        ], $this->hub?->commands(10));
    }

    /**
     * Off the allowlist, nothing reaches the hub: an action no enum has is a 400, a target the
     * snapshot does not hold is "not there any more", the terminal zone is not closed, and a skip
     * the player cannot make is not asked for.
     *
     * @return void
     */
    public function testNothingOffTheListReachesTheHub(): void
    {
        $this->desktop();
        [$cookie, $token] = $this->arrive();

        $refused = [
            ['/session', ['action' => 'poweroff']],
            ['/session', ['action' => 'logout']],
            ['/media', ['action' => 'raise']],
            ['/volume', ['action' => 'set']],
            ['/window', ['action' => 'minimize', 'target' => 'w1']],
            ['/media', []],
        ];

        foreach ($refused as [$path, $fields]) {
            $answer = self::answer(self::post($path, $cookie, ['_csrf' => $token] + $fields));
            self::assertSame(HttpStatusCode::BadRequest, $answer->status(), $path . ' ' . json_encode($fields));
        }

        $gone = [
            ['/window', ['action' => 'close', 'target' => 'w9']],
            ['/window', ['action' => 'close', 'target' => 'terminal']],
            ['/media', ['action' => 'previous']],
            ['/launch', ['target' => '/usr/bin/sh']],
            ['/launch', ['target' => 'hidden.desktop']],
        ];

        foreach ($gone as [$path, $fields]) {
            $answer = self::answer(self::post($path, $cookie, ['_csrf' => $token] + $fields));
            self::assertSame(HttpStatusCode::SeeOther, $answer->status(), $path);

            $page = self::answer(self::get('/')->with(RequestHeader::Cookie, self::cookie($answer, $cookie)));
            self::assertStringContainsString('That is not there any more.', $page->body(), $path);
        }

        self::assertSame([], $this->hub?->commands());
    }

    /**
     * A press without the page's token — another site's form, which the phone would send its
     * certificate with — is refused before it is read.
     *
     * @return void
     */
    public function testAPressWithoutTheTokenIsRefused(): void
    {
        $this->desktop();
        [$cookie] = $this->arrive();

        $forged  = self::answer(self::post('/session', $cookie, ['action' => 'lock']));
        $wrong   = self::answer(self::post('/session', $cookie, ['action' => 'lock', '_csrf' => str_repeat('0', 64)]));
        $noVisit = self::answer(self::post('/session', '', ['action' => 'lock', '_csrf' => str_repeat('0', 64)]));
        $read    = self::answer(self::get('/session'));

        self::assertSame(HttpStatusCode::Forbidden, $forged->status());
        self::assertSame(HttpStatusCode::Forbidden, $wrong->status());
        self::assertSame(HttpStatusCode::Forbidden, $noVisit->status());
        self::assertSame(HttpStatusCode::MethodNotAllowed, $read->status());
        self::assertSame([], $this->hub?->commands());
    }

    /**
     * The apps page lists what the launcher offers, each a button posting its id; a launch says
     * so on the page it lands on.
     *
     * @return void
     */
    public function testTheAppsPageStartsAnApp(): void
    {
        $this->desktop();
        $page = self::answer(self::get('/apps'));

        self::assertSame(HttpStatusCode::Ok, $page->status());
        self::assertStringContainsString('Editor<small>Text Editor</small>', $page->body());
        self::assertStringContainsString('name="target" value="org.example.Editor.desktop"', $page->body());

        $cookie = self::cookie($page);
        $launch = self::answer(self::post('/launch', $cookie, ['_csrf' => self::token($page), 'target' => 'org.example.Editor.desktop']));
        $after  = self::answer(self::get('/')->with(RequestHeader::Cookie, self::cookie($launch, $cookie)));

        self::assertStringContainsString('The app is starting.', $after->body());
    }

    /**
     * Without the launcher, the apps page says there is nothing to start.
     *
     * @return void
     */
    public function testNoLauncherNoApps(): void
    {
        $this->hub = new FakeHub(self::snapshots());
        $page      = self::answer(self::get('/apps'));

        self::assertSame(HttpStatusCode::ServiceUnavailable, $page->status());
        self::assertStringContainsString('ctui-wm runs without its launcher', $page->body());
    }

    /**
     * An icon a snapshot names is copied up and linked; one that is not a PNG is not.
     *
     * @return void
     */
    public function testIconsAreCopiedUpOnlyAsPngs(): void
    {
        $png  = sys_get_temp_dir() . '/ctui-remote-icon-' . bin2hex(random_bytes(4)) . '.png';
        $fake = $png . '.txt';
        file_put_contents($png, self::PNG);
        file_put_contents($fake, '<script>');
        $this->cleanup = [$png, $fake];

        $snapshots = self::snapshots();
        $snapshots['windows']['windows'][0]['icon_path'] = $png;
        $snapshots['windows']['windows'][1]['icon_path'] = $fake;
        $this->hub = new FakeHub($snapshots, self::apps());

        $body = self::answer(self::get('/'))->body();
        $name = substr(hash('sha256', $png), 0, 16) . '.png';
        $copy = dirname(__DIR__) . '/public/icons/' . $name;
        $this->cleanup[] = $copy;

        self::assertStringContainsString('<img class="icon" src="/icons/' . $name . '"', $body);
        self::assertSame(self::PNG, file_get_contents($copy));
        self::assertFileDoesNotExist(dirname(__DIR__) . '/public/icons/' . substr(hash('sha256', $fake), 0, 16) . '.png');
        self::assertSame(1, substr_count($body, '<img '));
    }

    /**
     * The page links its stylesheet and script by content, and tells the script how often to
     * fetch it again; the apps page less often.
     *
     * @return void
     */
    public function testThePageNamesItsAssetsByContentAndItsPolling(): void
    {
        $this->desktop();
        $body = self::answer(self::get('/'))->body();
        $apps = self::answer(self::get('/apps'))->body();

        foreach (['css/remote.css', 'js/remote.js'] as $asset) {
            [$dir, $name] = explode('/', $asset);
            $stamp = substr(hash_file('sha256', dirname(__DIR__) . '/public/assets/' . $asset), 0, 8);
            self::assertStringContainsString("/assets/{$dir}/v-{$stamp}/{$name}", $body);
        }

        self::assertStringContainsString('<script type="module" src="/assets/js/v-', $body);
        self::assertStringContainsString('<main data-poll="2000">', $body);
        self::assertStringContainsString('<main data-poll="10000">', $apps);
    }

    /**
     * What the script fetches: the page as a fragment, its title and its <main>, no document.
     *
     * @return void
     */
    public function testTheScriptGetsTheFragment(): void
    {
        $this->desktop();
        $fragment = self::answer(self::get('/')->with(RequestHeader::RequestedWith, 'XMLHttpRequest'))->body();

        self::assertStringStartsWith('<title>Desktop — ctui-remote</title>', $fragment);
        self::assertStringContainsString('<main data-poll="2000">', $fragment);
        self::assertStringNotContainsString('<html', $fragment);
        self::assertStringNotContainsString('<script', $fragment);
    }

    /**
     * The page as data, for a client asking for JSON; without ctui-wm, a 503 that says so.
     *
     * @return void
     */
    public function testThePageIsDataToAClientThatAsks(): void
    {
        $this->desktop();
        $answer = self::answer(self::get('/')->with(RequestHeader::Accept, 'application/json'));
        $state  = json_decode($answer->body(), true);

        self::assertSame(HttpStatusCode::Ok, $answer->status());
        self::assertSame('application/json', $answer->header(ResponseHeader::ContentType)?->value->render());
        self::assertSame('Accept', $answer->header(ResponseHeader::Vary)?->value->render());
        self::assertTrue($state['reachable']);
        self::assertSame(['name' => 'org.mpris.MediaPlayer2.player', 'identity' => 'Player', 'title' => 'Song',
            'artist' => 'Singer', 'playing' => true, 'can_previous' => false, 'can_next' => true], $state['player']);
        self::assertSame(['name' => 'speakers', 'label' => 'Speakers', 'percent' => 40, 'muted' => false], $state['sink']);
        self::assertSame(['terminal', 'w1', 'w2'], array_column($state['windows'], 'id'));
        self::assertSame([false, true, true], array_column($state['windows'], 'closable'));
        self::assertNull($state['windows'][1]['icon']);

        $this->hub?->stop();
        $this->hub = null;
        putenv('XDG_RUNTIME_DIR=' . sys_get_temp_dir() . '/ctui-remote-test-none');
        $down = self::answer(self::get('/')->with(RequestHeader::Accept, 'application/json'));

        self::assertSame(HttpStatusCode::ServiceUnavailable, $down->status());
        self::assertSame('{"reachable":false}', $down->body());
    }

    // ───────────────────────── fixtures ─────────────────────────

    private function desktop(): void
    {
        $this->hub = new FakeHub(self::snapshots(), self::apps());
    }

    /**
     * @return array<string, array<string, mixed>>
     */
    private static function snapshots(): array
    {
        return [
            'windows' => [
                'windows' => [
                    ['id' => 'w1', 'caption' => 'Editor <b>', 'class' => 'editor', 'app' => 'org.example.Editor', 'icon_path' => '', 'minimized' => false],
                    ['id' => 'w2', 'caption' => '', 'class' => 'thing', 'app' => '', 'icon_path' => '/nonexistent.png', 'minimized' => true],
                ],
                'active'   => 'w1',
                'terminal' => ['zone' => 'DP-1/main', 'focused' => false, 'title' => '~/src', 'icon_path' => ''],
            ],
            'media' => ['media' => [[
                'name' => 'org.mpris.MediaPlayer2.player', 'identity' => 'Player', 'status' => 'Playing',
                'title' => 'Song', 'artist' => 'Singer', 'can_next' => true, 'can_prev' => false,
            ]]],
            'volume' => ['volume' => ['loaded' => true, 'sinks' => [
                ['name' => 'hdmi', 'label' => 'HDMI', 'percent' => 100, 'mute' => false, 'default' => false],
                ['name' => 'speakers', 'label' => 'Speakers', 'percent' => 40, 'mute' => false, 'default' => true],
            ]]],
        ];
    }

    /**
     * @return array<string, mixed>
     */
    private static function apps(): array
    {
        return ['apps' => [
            ['id' => 'org.example.Editor.desktop', 'name' => 'Editor', 'generic' => 'Text Editor', 'icon_path' => ''],
            ['id' => 'shell.desktop', 'name' => 'Shell', 'generic' => '', 'icon_path' => ''],
        ]];
    }

    /**
     * A phone that has opened the page: its cookie and its token.
     *
     * @return array{string, string}
     */
    private function arrive(): array
    {
        $page = self::answer(self::get('/'));

        return [self::cookie($page), self::token($page)];
    }

    private static function answer(TestRequest $request): Answer
    {
        return $request
            ->withServer(ServerVariable::DocumentRoot, dirname(__DIR__) . '/public')
            ->answer();
    }

    private static function get(string $path): TestRequest
    {
        return TestRequest::get($path);
    }

    /**
     * @param array<string, string> $fields
     */
    private static function post(string $path, string $cookie, array $fields): TestRequest
    {
        $request = TestRequest::to(HttpMethod::Post, $path)
            ->withServer(ServerVariable::ContentType, FormEncoding::UrlEncoded->value)
            ->withBody(http_build_query($fields));

        return $cookie === '' ? $request : $request->with(RequestHeader::Cookie, $cookie);
    }

    private static function cookie(Answer $answer, string $previous = ''): string
    {
        $set = $answer->header(ResponseHeader::SetCookie)?->value->render();

        return $set === null ? $previous : explode(';', $set, 2)[0];
    }

    private static function token(Answer $answer): string
    {
        self::assertSame(1, preg_match('#name="_csrf" value="([0-9a-f]+)"#', $answer->body(), $match));

        return $match[1];
    }
}
