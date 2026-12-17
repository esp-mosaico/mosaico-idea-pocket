#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build the unsigned Photos share action. Signing is an explicit macOS step."""
import argparse
from pathlib import Path
import plistlib
import uuid

ROOT = "http://192.168.4.1"


def identifier(name):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "ai.mosaico.pocket.shortcut/" + name)).upper()


def attachment(**value):
    return {"WFSerializationType": "WFTextTokenAttachment", "Value": value}


def text(value):
    if isinstance(value, str):
        data = {"string": value}
    else:
        data = {"string": "\ufffc", "attachmentsByRange": {"{0, 1}": value["Value"]}}
    return {"WFSerializationType": "WFTextTokenString", "Value": data}


def headers(fields):
    items = [{"WFItemType": 0, "WFKey": text(k), "WFValue": text(v)} for k, v in fields.items()]
    return {"WFSerializationType": "WFDictionaryFieldValue",
            "Value": {"WFDictionaryFieldValueItems": items}}


def workflow():
    actions = []

    def add(action, label=None, **params):
        actions.append({"WFWorkflowActionIdentifier": "is.workflow.actions." + action,
                        "WFWorkflowActionParameters": params})
        if label:
            params["UUID"] = identifier(str(len(actions)) + "/" + action)
            return attachment(Type="ActionOutput", OutputUUID=params["UUID"], OutputName=label)

    session = add("downloadurl", "Contents of URL", WFURL=ROOT + "/api/shortcut/session",
                  WFHTTPMethod="GET", WFHTTPHeaders=headers({"X-Pocket-Join": "1"}))
    # Leave both URLs constant. An unrelated router's login page is not a session.
    token = add("text.match", "Matches", text=text(session),
                WFMatchTextPattern=r"(?<=\AMosaicoPocket-)[0-9a-f]{32}\z",
                WFMatchTextCaseSensitive=True)
    guard = identifier("connected")
    add("conditional", WFControlFlowMode=0, GroupingIdentifier=guard, WFCondition=100,
        WFInput={"Type": "Variable", "Variable": token})
    group = identifier("photos")
    add("repeat.each", WFControlFlowMode=0, GroupingIdentifier=group,
        WFInput=attachment(Type="ExtensionInput"))
    image = add("image.resize", "Resized Image", WFImageResizeKey="Longest Edge",
                WFImageResizeLength="320",
                WFImage=attachment(Type="Variable", VariableName="Repeat Item"))
    jpeg = add("image.convert", "Converted Image", WFInput=image,
               WFImageFormat="JPEG", WFImageCompressionQuality=0.9, WFImagePreserveMetadata=False)
    add("downloadurl", "Contents of URL", WFURL=ROOT + "/api/import/jpeg",
        WFHTTPMethod="POST", WFHTTPBodyType="File", WFRequestVariable=jpeg,
        WFHTTPHeaders=headers({"X-Pocket-Key": token, "Content-Type": "image/jpeg"}))
    receipts = add("repeat.each", "Repeat Results", WFControlFlowMode=2, GroupingIdentifier=group)
    add("showresult", Text=text(receipts))
    add("conditional", WFControlFlowMode=1, GroupingIdentifier=guard)
    add("showresult", Text=text("请在 Pocket 的 Wi-Fi 快传页扫码加入热点，再从「照片」分享。"))
    add("conditional", WFControlFlowMode=2, GroupingIdentifier=guard)
    return {
        "WFWorkflowName": "发到 Pocket",
        "WFWorkflowIcon": {"WFWorkflowIconStartColor": 4271458815, "WFWorkflowIconGlyphNumber": 59726},
        "WFWorkflowTypes": ["ActionExtension"],
        "WFWorkflowInputContentItemClasses": ["WFImageContentItem"],
        "WFWorkflowHasShortcutInputVariables": True,
        "WFWorkflowHasOutputFallback": False,
        "WFWorkflowOutputContentItemClasses": [],
        "WFQuickActionSurfaces": [],
        "WFWorkflowImportQuestions": [],
        "WFWorkflowClientVersion": "4018.0.4",
        "WFWorkflowMinimumClientVersion": 900,
        "WFWorkflowMinimumClientVersionString": "900",
        "WFWorkflowActions": actions,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(plistlib.dumps(workflow(), fmt=plistlib.FMT_BINARY))
