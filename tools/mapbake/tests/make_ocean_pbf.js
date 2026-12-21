// Writes the .osm.pbf copies of tests/ocean.osm and tests/fixture.osm with
// the test-only writer web/test/pbfwrite.js (made-up data, MIT):
//   node tools/mapbake/tests/make_ocean_pbf.js
'use strict';
const fs = require('fs');
const path = require('path');
const w = require('../../../web/test/pbfwrite.js');

for (const name of ['ocean', 'fixture']) {
  const data = w.fromXml(fs.readFileSync(path.join(__dirname, name + '.osm'), 'utf8'));
  fs.writeFileSync(path.join(__dirname, name + '.osm.pbf'), w.write(data, { per: 300 }));
  fs.writeFileSync(path.join(__dirname, name + '-raw-plain.osm.pbf'), w.write(data, { per: 7, compress: false, dense: false }));
}
