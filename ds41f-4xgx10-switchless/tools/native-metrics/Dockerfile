# One trial artifact: retain pinned model/runtime assets, replace both verified binaries.
ARG BASE_IMAGE
FROM ${BASE_IMAGE}
COPY --chmod=0755 dsgb10_rank dsfront /opt/spark-dsf/
COPY --chmod=0755 entrypoint.py /opt/spark-dsf/entrypoint.py
COPY profile.json /opt/spark-dsf/profile.json
COPY native-telemetry.md /opt/spark-dsf/docs/native-telemetry.md
ARG BASE_IMAGE
ARG SOURCE_REVISION
ARG ENGINE_SHA256
ARG FRONTEND_SHA256
ARG TRIAL_VERSION
LABEL org.opencontainers.image.revision="${SOURCE_REVISION}" \
      org.opencontainers.image.version="${TRIAL_VERSION}" \
      homeinfra.engine.sha256="${ENGINE_SHA256}" \
      homeinfra.build="off-Spark ARM64 cross-build" \
      homeinfra.checkpoint="authoritative pinned model and model_revision in /opt/spark-dsf/profile.json" \
      homeinfra.steering="unchanged inherited production argv; telemetry does not set steering" \
      spark-dsf.base.image="${BASE_IMAGE}" \
      spark-dsf.metadata.note="inherited runtime and legacy patch labels describe base history; profile and OCI revision describe this trial" \
      spark-dsf.frontend.sha256="${FRONTEND_SHA256}" \
      homeinfra.change="native independent engine and frontend telemetry; GPU gates pending" \
      homeinfra.status="UNQUALIFIED native telemetry trial" \
      org.opencontainers.image.source="https://github.com/ofan/spark-dsf" \
      spark-dsf.telemetry.schema="1" \
      spark-dsf.qualification="UNQUALIFIED: review and TP4 saturation parity serving-regression pending"
EXPOSE 9108 9109
