// Steps 1 and 2 of shackbox-setup, in the browser: check the package, make
// and check the hook package, lay out the card's files. No FPGA.BIN: the
// radio starts on ShackBox's fixed2 build of Open705's FPGA (FPGATEST.BIN,
// shipped with the release files, with VA3BPF's original as the spare
// FPGA/VA3BPF.BIN), and stock's FPGA is in the radio's own flash.
// The page (app.js) and the tests (tools/site_test/) both run this.
import { checkPackage, makeHookPackage, checkHookPackage, sha256hex, SetupError } from './ic705.js';
import { cardLayout, readSums, checkSplash, FPGATEST_SHA256, VA3BPF_SPARE, VA3BPF_SHA256 } from './card.js';

const pause = () => new Promise((r) => setTimeout(r, 0));   // let the page draw between steps

/**
 * @name, @data: the user's package. @release: loadRelease's result.
 * @splash: optional [name, bytes] of the user's own picture.
 * @opts: untestedOk (japaneseUntested, its old name), noStockCopy, and known / untested / stockMd5 /
 * mainSize / auxOmitted for tests.
 * @log(text): progress lines, like shackbox-setup's.
 */
export async function build({ name, data, release, splash = null, opts = {}, log = () => {} }) {
  log(`1. Checking ${name}`);
  await pause();
  const info = await checkPackage(name, data, opts);
  if (info.tested) log(`   ${info.name}, version ${info.version} (${info.region}): known, SHA-256 ${info.sha256}`);
  else {
    log(`   ${String(name).split(/[\\/]/).pop()}, version ${info.version} (${info.region}): NOT TESTED (box ticked): ` +
      `checked on a computer, not yet installed on a radio with ShackBox. SHA-256 ${info.sha256}`);
  }

  log('2. Making the hook package');
  await pause();
  const { name: datName, dat, line } = await makeHookPackage(data, release.hook, opts);
  log('   make_dat: ' + line);
  log("   check: only the hook's four places in the bootstrap differ from your package: OK");

  const files = { ...release.files };
  if (splash) files['SPLASH.BMP'] = checkSplash(splash[0], splash[1]);
  const stockName = info.tested ? info.name : String(name).split(/[\\/]/).pop();
  const layout = await cardLayout({ release: files, datName, dat, stockName, stock: data,
    noStockCopy: !!opts.noStockCopy });

  // a last look at what is about to be saved, made separately from the steps above
  await pause();
  const final = Object.fromEntries(layout);
  if ('IC-705/FPGA.BIN' in final) throw new SetupError("FPGA.BIN in the card's files; nothing saved");
  if (!final['IC-705/FPGATEST.BIN'] || (await sha256hex(final['IC-705/FPGATEST.BIN'])) !== FPGATEST_SHA256) {
    throw new SetupError("FPGATEST.BIN is not Open705's FPGA this page ships; nothing saved");
  }
  const spare = final['IC-705/' + VA3BPF_SPARE];
  if (!spare || (await sha256hex(spare)) !== VA3BPF_SHA256) {
    throw new SetupError(`${VA3BPF_SPARE} is not VA3BPF's original FPGA this page ships; nothing saved`);
  }
  log("   FPGATEST.BIN: ShackBox's fixed2 build of VA3BPF's Open705 FPGA, SHA-256 as pinned; no FPGA.BIN needed (stock's is in the radio)");
  log("   FPGA\\VA3BPF.BIN: VA3BPF's original FPGA, a spare for comparison testing, SHA-256 as pinned");
  const why = checkHookPackage(data, final['IC-705/' + datName], release.hook, { ...opts, origSha256: info.sha256 });
  if (why.length) throw new SetupError('the hook package failed its second check: ' + why.join('; '));
  const sums = readSums(new TextDecoder().decode(final['IC-705/SHA256SUMS.txt']));
  for (const [rel, d] of layout) {
    if (rel === 'IC-705/SHA256SUMS.txt') continue;
    if (sums[rel.slice('IC-705/'.length)] !== (await sha256hex(d))) throw new SetupError(`SHA256SUMS.txt does not match ${rel}`);
  }
  log('   every file checked again against SHA256SUMS.txt: OK');
  return { info, datName, dat, line, stockName, files: layout };
}
