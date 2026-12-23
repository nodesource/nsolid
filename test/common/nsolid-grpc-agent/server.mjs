import assert from 'node:assert';
import path from 'node:path';
import { parseArgs } from 'node:util';
import grpc from '@grpc/grpc-js';
import protoLoader from '@grpc/proto-loader';

import fixtures from '../fixtures.js';

const options = {
  'reject-auth': {
    type: 'boolean',
    default: false,
  },
  'tls': {
    type: 'boolean',
    default: false,
  },
  // With --tls: require a client certificate issued by this CA (a file in
  // test/fixtures/keys).
  'client-ca': {
    type: 'string',
  },
  'port': {
    type: 'string',
  },
  // Take exit events but never answer them, as a console that is reached but stuck.
  'hang-exit': {
    type: 'boolean',
    default: false,
  },
  'hang-assets': {
    type: 'boolean',
    default: false,
  },
  'fail-first-asset': {
    type: 'boolean',
    default: false,
  },
};

const args = parseArgs({ options });

const logsServiceProtoPath = 'opentelemetry/proto/collector/logs/v1/logs_service.proto';
const metricsServiceProtoPath = 'opentelemetry/proto/collector/metrics/v1/metrics_service.proto';
const traceServiceProtoPath = 'opentelemetry/proto/collector/trace/v1/trace_service.proto';
const serviceProtoPath = 'nsolid_service.proto';
const includeDirs = [path.resolve(import.meta.dirname,
                                  '../../../deps/opentelemetry-cpp/third_party/opentelemetry-proto'),
                     path.resolve(import.meta.dirname,
                                  '../../../agents/grpc/proto')];

const commandCallMap = new Map();

// Create a local server to receive data from
async function startServer(cb) {
  const server = new grpc.Server();
  let assets = 0;
  const opts = {
    keepCase: false,
    longs: String,
    enums: String,
    defaults: true,
    oneofs: true,
    includeDirs,
  };

  const packageDefinitionLogs = await protoLoader.load(logsServiceProtoPath, opts);
  const packageObjectLogs = grpc.loadPackageDefinition(packageDefinitionLogs);
  server.addService(packageObjectLogs.opentelemetry.proto.collector.logs.v1.LogsService.service, {
    Export: (data, callback) => {
      console.dir(data.request, { depth: null });
      // console.log('Logs received');
      callback(null, { message: 'Logs received' });
      cb(null, 'logs', data.request);
    },
  });

  const packageDefinitionMetrics = await protoLoader.load(metricsServiceProtoPath, opts);
  const packageObjectMetrics = grpc.loadPackageDefinition(packageDefinitionMetrics);
  server.addService(packageObjectMetrics.opentelemetry.proto.collector.metrics.v1.MetricsService.service, {
    Export: (data, callback) => {
      // console.dir(data, { depth: null });
      console.log('Metrics received');
      if (args.values['client-ca']) {
        data.request.peer = data.getAuthContext().sslPeerCertificate?.subject?.CN ?? null;
      }
      callback(null, { message: 'Metrics received' });
      cb(null, 'metrics', data.request);
    },
  });

  const packageDefinitionTrace = await protoLoader.load(traceServiceProtoPath, opts);
  const packageObjectTrace = grpc.loadPackageDefinition(packageDefinitionTrace);
  server.addService(packageObjectTrace.opentelemetry.proto.collector.trace.v1.TraceService.service, {
    Export: (data, callback) => {
      callback(null, { message: 'Trace received' });
      cb(null, 'spans', data.request);
    },
  });

  const packageDefinition = await protoLoader.load(serviceProtoPath, opts);
  const packageObject = grpc.loadPackageDefinition(packageDefinition);
  server.addService(packageObject.grpcagent.NSolidService.service, {
    Command: async (call) => {
      if (args.values['reject-auth']) {
        call.emit('error', { code: grpc.status.UNAUTHENTICATED,
                             details: 'Invalid token' });
        return;
      }

      // The 1st time this is called is because the Command rpc is up.
      // get the agentId from the metadata and store the call object in a map
      // so we can use it later to send commands to that specific agent
      const agentId = call.metadata.get('nsolid-agent-id')[0];
      commandCallMap.set(agentId, call);
      call.on('end', () => {
        console.log('end');
        // The client has finished sending
        // You can end the call here, unless the server already ended it.
        if (!call.writableEnded) {
          call.end();
        }
        // The agent may already have reconnected with a new call.
        if (commandCallMap.get(agentId) === call) {
          commandCallMap.delete(agentId);
        }
      });

      // The common name of the verified client certificate, if any.
      const peer = call.getAuthContext().sslPeerCertificate?.subject?.CN ?? null;
      process.send({ type: 'command', data: { agentId, metadata: call.metadata, peer } });
    },
    ExportAsset: async (call) => {
      const fail = args.values['fail-first-asset'] && ++assets === 1;
      let failed = false;
      const asset = {
        common: null,
        threadId: null,
        metadata: null,
        data: '',
        duration: null,
      };
      call._my_data = '';
      call.on('data', (data) => {
        if (fail && !failed) {
          failed = true;
          call.emit('error', { code: grpc.status.INTERNAL, details: 'Test upload failure' });
          process.send({ type: 'asset_failed' });
        }
        asset.common = data.common;
        asset.threadId = data.threadId;
        asset.metadata = data.metadata;
        asset.data += data.data;
        if (data.complete) {
          asset.duration = data.duration;
        }
      });
      call.on('error', (err) => {
        console.error('[ExportAsset] error', err);
      });
      call.on('end', () => {
        if (failed || args.values['hang-assets']) return;
        call.end();
        process.send({ type: asset.common.command,
                       data: { msg: asset, metadata: call.metadata } });
      });
    },
    ExportBlockedLoop: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'loop_blocked',
                     data: { msg: call.request, metadata: call.metadata } });
    },
    ExportCommandError: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
    },
    ExportContinuousProfile: async (call) => {
      const asset = {
        common: null,
        threadId: null,
        metadata: null,
        data: '',
        duration: null,
        startTs: null,
        endTs: null,
      };
      call.on('data', (data) => {
        asset.common = data.common;
        asset.threadId = data.threadId;
        asset.metadata = data.metadata;
        asset.data += data.data;
        if (data.complete) {
          asset.duration = data.duration;
          asset.startTs = data.startTs;
          asset.endTs = data.endTs;
        }
      });
      call.on('error', (err) => {
        console.error('[ExportContinuousProfile] error', err);
      });
      call.on('end', () => {
        call.end();
        process.send({ type: asset.common.command,
                       data: { msg: asset, metadata: call.metadata, continuous: true } });
      });
    },
    ExportExit: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      if (!args.values['hang-exit']) {
        callback(null, {});
      }
      process.send({ type: 'exit', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportInfo: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'info', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportMetrics: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'metrics_cmd', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportPackages: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'packages', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportReconfigure: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'reconfigure', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportSourceCode: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'source_code', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportStartupTimes: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'startup_times', data: { msg: call.request, metadata: call.metadata } });
    },
    ExportUnblockedLoop: (call, callback) => {
      // Extract data from the request object
      console.dir(call.request, { depth: null });
      console.dir(call.metadata, { depth: null });
      callback(null, {});
      process.send({ type: 'loop_unblocked', data: { msg: call.request, metadata: call.metadata } });
    },
  });

  let credentials;
  if (args.values.tls) {
    const key =
      fixtures.readKey(path.join('selfsigned-no-keycertsign', 'key.pem'));
    const cert =
      fixtures.readKey(path.join('selfsigned-no-keycertsign', 'cert.pem'));
    const clientCa = args.values['client-ca'];
    credentials = grpc.ServerCredentials.createSsl(
      clientCa ? fixtures.readKey(clientCa) : null,
      [{
        cert_chain: cert,
        private_key: key,
      }],
      // True: every client must present a certificate issued by clientCa.
      Boolean(clientCa));
  } else {
    credentials = grpc.ServerCredentials.createInsecure();
  }

  return new Promise((resolve, reject) => {
    server.bindAsync(`localhost:${args.values.port || 0}`, credentials, (err, port) => {
      if (err) {
        reject(err);
        return;
      }
      server.start();
      resolve({ server, port });
    });
  });
}

const { server, port } = await startServer((err, type, data) => {
  assert.ifError(err);
  process.send({ type, data });
});

process.send({ type: 'port', port });
process.on('message', (message) => {
  if (message.type === 'profile') {
    sendCpuProfile(message.agentId, message.requestId, message.options);
  } else if (message.type === 'heap_profile') {
    sendHeapProfile(message.agentId, message.requestId, message.options);
  } else if (message.type === 'heap_sampling') {
    sendHeapSampling(message.agentId, message.requestId, message.options);
  } else if (message.type === 'info') {
    sendInfo(message.agentId, message.requestId);
  } else if (message.type === 'metrics') {
    sendMetrics(message.agentId, message.requestId);
  } else if (message.type === 'packages') {
    sendPackages(message.agentId, message.requestId);
  } else if (message.type === 'reconfigure') {
    sendReconfigure(message.agentId, message.requestId, message.config);
  } else if (message.type === 'snapshot') {
    sendHeapSnapshot(message.agentId, message.requestId, message.options);
  } else if (message.type === 'source_code') {
    sendSourceCode(message.agentId, message.requestId, message.options);
  } else if (message.type === 'startup_times') {
    sendStartupTimes(message.agentId, message.requestId);
  } else if (message.type === 'end_command_stream') {
    endCommandStream(message.agentId, message.burst);
  } else if (message.type === 'close') {
    server.forceShutdown();
    process.exit(0);
  }
});

// Send `burst` info commands, then end the command stream at once, as a
// Console that goes away while the agent still has commands to answer.
function endCommandStream(agentId, burst = 0) {
  const call = commandCallMap.get(agentId);
  if (!call) {
    return;
  }

  commandCallMap.delete(agentId);
  for (let i = 0; i < burst; i++) {
    call.write({ requestId: `burst-${i}`, id: agentId, command: 'info', args: {} });
  }

  call.end();
}

async function sendCommand(command, agentId, requestId, args = {}) {
  return new Promise((resolve, reject) => {
    const call = commandCallMap.get(agentId);
    if (!call) {
      reject(new Error(`No call object found for agentId ${agentId}`));
    }

    const req = {
      requestId,
      id: agentId,
      command,
      args,
    };

    call.write(req);
    call.once('data', (runtimeResponse) => {
      resolve();
    });
  });
}

async function sendCpuProfile(agentId, requestId, options) {
  const args = {
    profile: options,
  };

  return sendCommand('profile', agentId, requestId, args);
}

async function sendHeapProfile(agentId, requestId, options) {
  const args = {
    profile: options,
  };

  return sendCommand('heap_profile', agentId, requestId, args);
}

async function sendHeapSampling(agentId, requestId, options) {
  const args = {
    profile: options,
  };

  return sendCommand('heap_sampling', agentId, requestId, args);
}

async function sendHeapSnapshot(agentId, requestId, options) {
  const args = {
    profile: options,
  };

  return sendCommand('snapshot', agentId, requestId, args);
}

async function sendInfo(agentId, requestId) {
  return sendCommand('info', agentId, requestId);
}

async function sendMetrics(agentId, requestId) {
  return sendCommand('metrics', agentId, requestId);
}

async function sendPackages(agentId, requestId) {
  return sendCommand('packages', agentId, requestId);
}

async function sendReconfigure(agentId, requestId, reconfigure) {
  const args = {
    reconfigure,
  };

  return sendCommand('reconfigure', agentId, requestId, args);
}

async function sendSourceCode(agentId, requestId, options) {
  const args = {
    sourceCode: options,
  };

  return sendCommand('source_code', agentId, requestId, args);
}

async function sendStartupTimes(agentId, requestId) {
  return sendCommand('startup_times', agentId, requestId);
}
