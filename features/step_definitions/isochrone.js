import assert from 'node:assert/strict';
import { Then } from '@cucumber/cucumber';

Then(/^the isochrone response should contain (\d+) (MultiPolygon|MultiLineString) features$/, function (count, type) {
  assert.equal(this.response.statusCode, 200);
  const result = JSON.parse(this.body);
  assert.equal(result.code, 'Ok');
  assert.equal(result.type, 'FeatureCollection');
  assert.equal(result.features.length, Number(count));
  for (const { geometry, properties } of result.features) {
    assert.equal(geometry.type, type);
    assert.ok(properties.contour_seconds > 0);
    const rings = type === 'MultiPolygon' ? geometry.coordinates.flat() : geometry.coordinates;
    assert.ok(rings.length > 0);
    for (const ring of rings) {
      assert.ok(ring.length >= 5);
      assert.deepEqual(ring.at(0), ring.at(-1));
    }
  }
});

Then(/^the isochrone should fail with (\w+)$/, function (code) {
  assert.equal(this.response.statusCode, 400);
  const result = JSON.parse(this.body);
  assert.equal(result.code, code);
  assert.ok(!Object.hasOwn(result, 'features'));
});
