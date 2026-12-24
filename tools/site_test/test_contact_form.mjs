// Checks of the Contact page's feedback form (Bruce, 2026-12-24: "a place
// for suggestions, bugs, and comments that get emailed to me from the web
// site"; the site has no server, so a form service emails them):
//
//   node tools/site_test/test_contact_form.mjs
//
// 1. The form exists, asks what kind (suggestion, bug, comment), needs a
//    message, and has a honeypot field for spam robots.
// 2. It posts only to Formspree (https://formspree.io/f/...), and the page's
//    CSP allows form posts there and nowhere else.
// 3. Until the form's ID is set, the form is hidden (no broken form shown).
// 4. No personal email address is on the page: the only address is
//    contact@shackbox.app; the form service holds Bruce's.
// 5. The footer no longer says the site sends nothing to other sites.
// Prints "test_contact_form: N checks, M failed".
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (p) => fs.readFileSync(path.join(ROOT, p), 'utf8').replace(/\r\n/g, '\n');

let checks = 0, failed = 0;
function ok(cond, what) {
  checks++;
  if (!cond) { failed++; console.log('FAIL: ' + what); }
}

const html = read('site/contact/index.html');
const form = /<form\b[^>]*id="feedback-form"[^>]*>([\s\S]*?)<\/form>/.exec(html);
ok(form, 'the Contact page has a form id="feedback-form"');
const tag = form ? /<form\b[^>]*>/.exec(form[0])[0] : '';
const body = form ? form[1] : '';

// 1. its fields
ok(/method="post"/i.test(tag), 'the form posts (method="post")');
for (const kind of ['Suggestion', 'Bug', 'Comment'])
  ok(new RegExp(`<option[^>]*>${kind}</option>`).test(body), `the kind list offers ${kind}`);
ok(/<textarea\b[^>]*name="message"[^>]*\brequired\b/.test(body), 'a message is required');
ok(/name="_gotcha"/.test(body) && /name="_gotcha"[^>]*tabindex="-1"/.test(body), 'a honeypot field (_gotcha) out of the tab order');
const emailInput = (body.match(/<input\b[^>]*>/g) || []).find((t) => /\bname="email"/.test(t)) || '';
ok(/\btype="email"/.test(emailInput), 'an email field for a reply (type="email", name="email")');
ok(emailInput && !/\brequired\b/.test(emailInput), 'the reply email is optional');
ok(!/type="password"/.test(body), 'no password field');

// 2. where it posts, and the CSP
const action = /action="([^"]*)"/.exec(tag);
ok(action && /^https:\/\/formspree\.io\/f\/[A-Za-z0-9]+$/.test(action[1]), 'it posts to https://formspree.io/f/<id>');
const csp = /http-equiv="Content-Security-Policy" content="([^"]*)"/.exec(html);
ok(csp && /form-action https:\/\/formspree\.io(;|$)/.test(csp[1]), "the CSP's form-action is https://formspree.io only");
ok(csp && /^default-src 'self'; script-src 'self';/.test(csp[1]), "the CSP keeps default-src and script-src 'self'");
ok(!/<script\b(?![^>]*\bsrc=)/.test(html), 'no inline script');

// 3. hidden until the ID is set
const placeholder = action && /PLACEHOLDER/.test(action[1]);
ok(!placeholder || /\bhidden\b/.test(tag), 'a form with the placeholder ID is hidden');
ok(!placeholder || /id="feedback-soon"/.test(html), 'and the page says where to write meanwhile');
ok(placeholder || !/\bhidden\b/.test(tag), 'a form with its real ID is shown (not hidden)');
ok(placeholder || !/id="feedback-soon"/.test(html), 'and the "opens soon" note is gone');

// 4. no personal address
const mails = html.match(/[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}/g) || [];
ok(mails.every((m) => m === 'contact@shackbox.app'), 'the only email address on the page is contact@shackbox.app');

// 5. the footer's promise
ok(!/loads nothing from other sites/.test(html) || /Formspree/.test(html.split('<footer')[1] || ''),
   'the footer says the form goes to Formspree');

console.log(`test_contact_form: ${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
