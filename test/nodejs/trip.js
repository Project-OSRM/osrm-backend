// Test trip service functionality for solving traveling salesman problem
import flatbuffers from 'flatbuffers';
import test from 'tape';
import { OSRM, FBResult, data_path, mld_data_path, three_test_coordinates, two_test_coordinates } from './constants.js';

test('trip: trip in Monaco with flatbuffers format', (assert) => {
  assert.plan(2);
  const osrm = new OSRM(data_path);
  osrm.trip({coordinates: two_test_coordinates, format: 'flatbuffers'}, (err, trip) => {
    assert.ifError(err);
    const fb = FBResult.getRootAsFBResult(new flatbuffers.ByteBuffer(trip));
    assert.equal(fb.routesLength(), 1);
  });
});

test('trip: trip in Monaco', (assert) => {
  assert.plan(2);
  const osrm = new OSRM(data_path);
  osrm.trip({coordinates: two_test_coordinates}, (err, trip) => {
    assert.ifError(err);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t].geometry);
    }
  });
});

test('trip: continue straight constrains the middle stop of a fixed-end trip', async (assert) => {
  const osrm = new OSRM(data_path);
  const [via, endpoint] = two_test_coordinates;
  const options = {
    coordinates: [endpoint, via, endpoint],
    source: 'first',
    destination: 'last',
    roundtrip: false,
  };
  const getDuration = (continue_straight) => new Promise((resolve, reject) => {
    osrm.trip({ ...options, continue_straight }, (error, result) => {
      if (error) reject(error);
      else resolve(result.trips[0].duration);
    });
  });
  try {
    const [allow, straight] = await Promise.all([getDuration(false), getDuration(true)]);
    assert.ok(straight > allow, 'the trip takes a detour to continue through the middle stop');
  } catch (error) {
    assert.ifError(error);
  }
  assert.end();
});

test('trip: rejects invalid continuation options', (assert) => {
  const osrm = new OSRM(data_path);
  const coordinates = two_test_coordinates;
  assert.throws(
    () => osrm.trip({ coordinates, continue_straight: 'true' }, () => {}),
    /continue_straight.*must be boolean or null/,
  );
  const options = {
    coordinates,
    get continue_straight() {
      throw new Error('continuation getter failed');
    },
  };
  assert.throws(() => osrm.trip(options, () => {}), /continuation getter failed/);
  assert.throws(
    () => osrm.trip({ coordinates, skip_unreachable: 'true' }, () => {}),
    /skip_unreachable.*must be a boolean/,
  );
  assert.throws(() => osrm.trip({
    coordinates,
    get skip_unreachable() {
      throw new Error('skip getter failed');
    },
  }, () => {}), /skip getter failed/);
  assert.end();
});

test('trip: expose blocked stops and preserve input slots on partial trips', async (assert) => {
  const osrm = new OSRM(data_path);
  const [start, end] = two_test_coordinates;
  const options = {
    coordinates: [start, [7.4, 43.754], end],
    // Keep the middle stop on a disconnected stretch of La Provençale.
    radiuses: [null, 35, null],
    source: 'first',
    destination: 'last',
    continue_straight: true,
  };
  const run = (format, skip_unreachable) => new Promise(resolve => {
    osrm.trip({ ...options, format, skip_unreachable }, (error, trip) => resolve({ error, trip }));
  });
  for (const format of ['json', 'flatbuffers']) {
    const failure = await run(format, false);
    assert.deepEqual(failure.error.blocked_stop_indices, [1]);
    const { error, trip } = await run(format, true);
    assert.ifError(error);
    if (format === 'json') {
      assert.deepEqual(trip.blocked_stop_indices, [1]);
      assert.equal(trip.waypoints[1], null);
      assert.equal(trip.waypoints[2].waypoint_index, 1);
      assert.equal(trip.trips[0].legs.length, 2);
    } else {
      const fb = FBResult.getRootAsFBResult(new flatbuffers.ByteBuffer(trip));
      assert.deepEqual(Array.from(fb.blockedStopIndicesArray()), [1]);
      assert.equal(fb.waypointsLength(), 3);
      assert.equal(fb.waypoints(1).location(), null);
      assert.equal(fb.waypoints(2).waypointIndex(), 1);
      assert.equal(fb.routes(0).legsLength(), 2);
    }
  }
  assert.end();
});

test('trip: trip in Monaco as a buffer', (assert) => {
  assert.plan(3);
  const osrm = new OSRM(data_path);
  osrm.trip({coordinates: two_test_coordinates}, { format: 'json_buffer' }, (err, trip) => {
    assert.ifError(err);
    assert.ok(trip instanceof Buffer);
    trip = JSON.parse(trip);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t].geometry);
    }
  });
});

test('trip: trip with many locations in Monaco', (assert) => {
  assert.plan(2);

  const many = 5;

  const osrm = new OSRM(data_path);
  const opts = {coordinates: three_test_coordinates.slice(0, many)};
  osrm.trip(opts, (err, trip) => {
    assert.ifError(err);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t].geometry);
    }
  });
});

test('trip: throws with too few or invalid args', (assert) => {
  assert.plan(3);
  const osrm = new OSRM(data_path);
  assert.throws(() => { osrm.trip({coordinates: two_test_coordinates}); },
    /Two arguments required/);
  assert.throws(() => { osrm.trip(null, (err, trip) => {}); },
    /First arg must be an object/);
  assert.throws(() => { osrm.trip({coordinates: two_test_coordinates}, { format: 'invalid' }, (err, trip) => {}); },
    /format must be a string:/);
});

test('trip: throws with bad params', (assert) => {
  assert.plan(14);
  const osrm = new OSRM(data_path);
  assert.throws(() => { osrm.trip({coordinates: []}, (err) => {}); });
  assert.throws(() => { osrm.trip({}, (err, trip) => {}); },
    /Must provide a coordinates property/);
  assert.throws(() => { osrm.trip({
    coordinates: null
  }, (err, trip) => {}); },
  /Coordinates must be an array of \(lon\/lat\) pairs/);
  assert.throws(() => { osrm.trip({
    coordinates: three_test_coordinates[0]
  }, (err, trip) => {}); },
  /Coordinates must be an array of \(lon\/lat\) pairs/);
  assert.throws(() => { osrm.trip({
    coordinates: [three_test_coordinates[0][0], three_test_coordinates[0][1]]
  }, (err, trip) => {}); },
  /Coordinates must be an array of \(lon\/lat\) pairs/);
  assert.throws(() => { osrm.trip({
    coordinates: two_test_coordinates,
    hints: null
  }, (err, trip) => {}); },
  /Hints must be an array of strings\/null/);
  const options = {
    coordinates: [three_test_coordinates[0], three_test_coordinates[1]],
    hints: three_test_coordinates[0]
  };
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /Hint must be null or string/);
  options.hints = [null];
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /Hints array must have the same length as coordinates array/);
  delete options.hints;
  options.geometries = 'false';
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /'geometries' param must be one of \[polyline, polyline6, geojson\]/);
  delete options.geometries;
  options.source = false;
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /Source must be a string: \[any, first\]/);
  options.source = 'false';
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /'source' param must be one of \[any, first\]/);
  delete options.source;
  options.destination = true;
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /Destination must be a string: \[any, last\]/);
  options.destination = 'true';
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /'destination' param must be one of \[any, last\]/);
  options.roundtrip = 'any';
  assert.throws(() => { osrm.trip(options, (err, trip) => {}); },
    /'roundtrip' param must be a boolean/);
});

test('trip: routes Monaco using shared memory', (assert) => {
  assert.plan(2);
  const osrm = new OSRM();
  osrm.trip({coordinates: two_test_coordinates}, (err, trip) => {
    assert.ifError(err);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t].geometry);
    }
  });
});

test('trip: routes Monaco with hints', (assert) => {
  assert.plan(5);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: two_test_coordinates,
    steps: false
  };
  osrm.trip(options, (err, first) => {
    assert.ifError(err);
    for (let t = 0; t < first.trips.length; t++) {
      assert.ok(first.trips[t].geometry);
    }
    const hints = first.waypoints.map((wp) => { return wp.hint; });
    assert.ok(hints.every((h) => { return typeof h === 'string'; }));
    options.hints = hints;

    osrm.trip(options, (err, second) => {
      assert.ifError(err);
      assert.deepEqual(first, second);
    });
  });
});

test('trip: trip through Monaco with geometry compression', (assert) => {
  assert.plan(2);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: [three_test_coordinates[0], three_test_coordinates[1]]
  };
  osrm.trip(options, (err, trip) => {
    assert.ifError(err);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.equal('string', typeof trip.trips[t].geometry);
    }
  });
});

test('trip: trip through Monaco without geometry compression', (assert) => {
  assert.plan(2);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: two_test_coordinates,
    geometries: 'geojson'
  };
  osrm.trip(options, (err, trip) => {
    assert.ifError(err);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(Array.isArray(trip.trips[t].geometry.coordinates));
    }
  });
});

test('trip: trip through Monaco with speed annotations options', (assert) => {
  assert.plan(12);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: two_test_coordinates,
    steps: true,
    annotations: ['speed'],
    overview: 'false'
  };
  osrm.trip(options, (err, trip) => {
    assert.ifError(err);
    assert.equal(trip.trips.length, 1);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t]);
      assert.ok(trip.trips[t].legs.every((l) => { return l.steps.length > 0; }), 'every leg has steps');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation; }), 'every leg has annotations');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation.speed; }), 'every leg has annotations for speed');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.weight; }), 'has no annotations for weight');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.datasources; }), 'has no annotations for datasources');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.duration; }), 'has no annotations for duration');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.distance; }), 'has no annotations for distance');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.nodes; }), 'has no annotations for nodes');
      assert.notOk(trip.trips[t].geometry);
    }
  });
});

test('trip: trip through Monaco with several (duration, distance, nodes) annotations options', (assert) => {
  assert.plan(12);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: two_test_coordinates,
    steps: true,
    annotations: ['duration', 'distance', 'nodes'],
    overview: 'false'
  };
  osrm.trip(options, (err, trip) => {
    assert.ifError(err);
    assert.equal(trip.trips.length, 1);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t]);
      assert.ok(trip.trips[t].legs.every((l) => { return l.steps.length > 0; }), 'every leg has steps');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation; }), 'every leg has annotations');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation.duration; }), 'every leg has annotations for duration');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation.distance; }), 'every leg has annotations for distance');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation.nodes; }), 'every leg has annotations for nodes');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.weight; }), 'has no annotations for weight');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.datasources; }), 'has no annotations for datasources');
      assert.notOk(trip.trips[t].legs.every((l) => { return l.annotation.speed; }), 'has no annotations for speed');
      assert.notOk(trip.trips[t].geometry);
    }
  });
});

test('trip: trip through Monaco with options', (assert) => {
  assert.plan(6);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: two_test_coordinates,
    steps: true,
    annotations: true,
    overview: 'false'
  };
  osrm.trip(options, (err, trip) => {
    assert.ifError(err);
    assert.equal(trip.trips.length, 1);
    for (let t = 0; t < trip.trips.length; t++) {
      assert.ok(trip.trips[t]);
      assert.ok(trip.trips[t].legs.every((l) => { return l.steps.length > 0; }), 'every leg has steps');
      assert.ok(trip.trips[t].legs.every((l) => { return l.annotation; }), 'every leg has annotations');
      assert.notOk(trip.trips[t].geometry);
    }
  });
});

test('trip: routes Monaco with null hints', (assert) => {
  assert.plan(1);
  const osrm = new OSRM(data_path);
  const options = {
    coordinates: [three_test_coordinates[0], three_test_coordinates[1]],
    hints: [null, null]
  };
  osrm.trip(options, (err, second) => {
    assert.ifError(err);
  });
});

test('trip: service combinations that are not implemented', (assert) => {
  assert.plan(1);
  const osrm = new OSRM(data_path);

  // no fixed start, no fixed end, non-roundtrip
  const options = {
    coordinates: two_test_coordinates,
    source: 'any',
    destination: 'any',
    roundtrip: false
  };
  osrm.trip(options, (err, second) => {
    assert.equal('NotImplemented', err.message);
  });
});

test('trip: fixed start and end combinations', (assert) => {
  assert.plan(21);
  const osrm = new OSRM(data_path);

  const options = {
    coordinates: two_test_coordinates,
    source: 'first',
    destination: 'last',
    roundtrip: false,
    geometries: 'geojson'
  };

  // variations of non roundtrip
  const nonRoundtripChecks = function(options) {
    osrm.trip(options, (err, fseTrip) => {
      assert.ifError(err);
      assert.equal(1, fseTrip.trips.length);
      const coordinates = fseTrip.trips[0].geometry.coordinates;
      assert.notEqual(JSON.stringify(coordinates[0]), JSON.stringify(coordinates[coordinates.length - 1]));
    });
  };

  // variations of roundtrip
  const roundtripChecks = function(options) {
    osrm.trip(options, (err, trip) => {
      assert.ifError(err);
      assert.equal(1, trip.trips.length);
      const coordinates = trip.trips[0].geometry.coordinates;
      assert.equal(JSON.stringify(coordinates[0]), JSON.stringify(coordinates[coordinates.length - 1]));
    });
  };

  // fixed start and end, non-roundtrip
  nonRoundtripChecks(options);

  // fixed start, non-roundtrip
  delete options.destination;
  options.source = 'first';
  nonRoundtripChecks(options);

  // fixed end, non-roundtrip
  delete options.source;
  options.destination = 'last';
  nonRoundtripChecks(options);

  // roundtrip, source and destination not specified
  roundtripChecks({coordinates: options.coordinates, geometries: options.geometries});

  // roundtrip, fixed destination
  options.roundtrip = true;
  delete options.source;
  options.destination = 'last';
  roundtripChecks(options);

  //roundtrip, fixed source
  delete options.destination;
  options.source = 'first';
  roundtripChecks(options);

  // roundtrip, non-fixed source, non-fixed destination
  options.source = 'any';
  options.destination = 'any';
  roundtripChecks(options);
});

test('trip: trip in Monaco without motorways', (assert) => {
  assert.plan(3);
  const osrm = new OSRM({path: mld_data_path, algorithm: 'MLD'});
  const options = {
    coordinates: two_test_coordinates,
    exclude: ['motorway']
  };
  osrm.trip(options, (err, response) => {
    assert.ifError(err);
    assert.equal(response.waypoints.length, 2);
    assert.equal(response.trips.length, 1);
  });
});


test('trip: throws on disabled geometry', (assert) => {
  assert.plan(1);
  const osrm = new OSRM({'path': data_path, 'disable_feature_dataset': ['ROUTE_GEOMETRY']});
  const options = {
    coordinates: three_test_coordinates.concat(three_test_coordinates),
  };
  osrm.trip(options, (err, route) => {
    console.log(err);
    assert.match(err.message, /DisabledDatasetException/);
  });
});

test('trip: ok on disabled geometry', (assert) => {
  assert.plan(2);
  const osrm = new OSRM({'path': data_path, 'disable_feature_dataset': ['ROUTE_GEOMETRY']});
  const options = {
    steps: false,
    overview: 'false',
    annotations: false,
    skip_waypoints: true,
    coordinates: three_test_coordinates.concat(three_test_coordinates),
  };
  osrm.trip(options, (err, response) => {
    assert.ifError(err);
    assert.equal(response.trips.length, 1);
  });
});

test('trip: throws on disabled steps', (assert) => {
  assert.plan(1);
  const osrm = new OSRM({'path': data_path, 'disable_feature_dataset': ['ROUTE_STEPS']});
  const options = {
    steps: true,
    coordinates: three_test_coordinates.concat(three_test_coordinates),
  };
  osrm.trip(options, (err, route) => {
    console.log(err);
    assert.match(err.message, /DisabledDatasetException/);
  });
});

test('trip: ok on disabled steps', (assert) => {
  assert.plan(8);
  const osrm = new OSRM({'path': data_path, 'disable_feature_dataset': ['ROUTE_STEPS']});
  const options = {
    steps: false,
    overview: 'simplified',
    annotations: true,
    coordinates: three_test_coordinates.concat(three_test_coordinates),
  };
  osrm.trip(options, (err, response) => {
    assert.ifError(err);
    assert.ok(response.waypoints);
    assert.ok(response.trips);
    assert.equal(response.trips.length, 1);
    assert.ok(response.trips[0].geometry, 'trip has geometry');
    assert.ok(response.trips[0].legs, 'trip has legs');
    assert.notok(response.trips[0].legs.every(l => { return l.steps.length > 0; }), 'every leg has steps');
    assert.ok(response.trips[0].legs.every(l => { return l.annotation;}), 'every leg has annotations');
  });
});
