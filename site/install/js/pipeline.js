// Steps 1 to 3 of shackbox-setup, in the browser: check the package, make
// FPGA.BIN, make and check the hook package, lay out the card's files.
// The page (app.js) and the tests (tools/site_test/) both run this.
import { checkPackage, makeFpga, makeHookPackage, checkHookPackage, sha256hex, SetupError } from './ic705.js';
import { cardLayout, readSums, checkSplash } from './card.js';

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

  log('2. Making FPGA.BIN');
  await pause();
  const { fpga, tag } = await makeFpga(data, info);
  log(`   FPGA.BIN, tag ${tag}, ${fpga.length} bytes${info.fpga_sha256 ? ', SHA-256 as expected' : ''}`);

  log('3. Making the hook package');
  await pause();
  const { name: datName, dat, line } = await makeHookPackage(data, release.hook, opts);
  log('   make_dat: ' + line);
  log("   check: only the hook's four places in the bootstrap differ from your package: OK");

  const files = { ...release.files };
  if (splash) files['SPLASH.BMP'] = checkSplash(splash[0], splash[1]);
  const stockName = info.tested ? info.name : String(name).split(/[\\/]/).pop();
  const layout = await cardLayout({ release: files, fpga, datName, dat, stockName, stock: data,
    noStockCopy: !!opts.noStockCopy });

  // a last look at what is about to be saved, made separately from the steps above
  await pause();
  const final = Object.fromEntries(layout);
  if (info.fpga_sha256 && (await sha256hex(final['IC-705/FPGA.BIN'])) !== info.fpga_sha256) {
    throw new SetupError('FPGA.BIN changed after it was checked; nothing saved');
  }
  const why = checkHookPackage(data, final['IC-705/Firmware/' + datName], release.hook, { ...opts, origSha256: info.sha256 });
  if (why.length) throw new SetupError('the hook package failed its second check: ' + why.join('; '));
  const sums = readSums(new TextDecoder().decode(final['IC-705/SHA256SUMS.txt']));
  for (const [rel, d] of layout) {
    if (rel === 'IC-705/SHA256SUMS.txt') continue;
    if (sums[rel.slice('IC-705/'.length)] !== (await sha256hex(d))) throw new SetupError(`SHA256SUMS.txt does not match ${rel}`);
  }
  log('   every file checked again against SHA256SUMS.txt: OK');
  return { info, fpga, tag, datName, dat, line, stockName, files: layout };
}
