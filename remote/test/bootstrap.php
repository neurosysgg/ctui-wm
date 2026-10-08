<?php

/**
 * The remote's PHPUnit bootstrap: composer for PHPUnit, then the remote's autoloader — which loads
 * the framework and boots {@link \CtuiRemote\Remote} — then the framework's test support, for
 * {@link \Phpanta\Test\TestRequest}.
 */

declare(strict_types=1);

require dirname(__DIR__) . '/vendor/autoload.php';
require dirname(__DIR__) . '/autoload.php';
require dirname(__DIR__) . '/phpanta/test/autoload.php';
require __DIR__ . '/FakeHub.php';

// What tools/setup.php makes on a real host: the session key the form tokens are sealed under.
require dirname(__DIR__) . '/tools/setup.php';

// App::webroot() asks the server, not the request: what ctui-remote hands php-cgi.
$_SERVER['DOCUMENT_ROOT'] = dirname(__DIR__) . '/public';
