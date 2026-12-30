import sys,re
sys.path.insert(0,"work/tools2")
import whoreach
F,rev=whoreach.load(sys.argv[2])
KEY=['vkCmdDraw','vkCmdDrawIndexed','vkCmdDispatch','vkCmdBindDescriptorSets','vkCmdPushDescriptorSetKHR','vkCmdBeginRenderPass','vkCmdNextSubpass','vkCmdEndRenderPass','vkCmdExecuteCommands','vkCreateGraphicsPipelines','vkCreateComputePipelines','vkQueueSubmit','vkCreateFramebuffer','vkCreateRenderPass','vkCreateImage','vkCreateImageView','vkCmdCopyImage','vkCmdBlitImage','vkCmdResolveImage','vkCmdCopyBufferToImage','vkCmdClearAttachments','vkAllocateMemory','vkQueuePresentKHR','vkCreateSwapchainKHR','vkUpdateDescriptorSets','vkCreateDevice','vkCmdPipelineBarrier','vkBindImageMemory','vkCreateShaderModule','vkCmdBindPipeline','vkAcquireNextImageKHR','vkEndCommandBuffer','vkBeginCommandBuffer','vkResetCommandBuffer','vkFreeCommandBuffers','vkDestroyDevice']
cur=None
for l in open(sys.argv[1]):
    m=re.match(r'#### ([0-9a-f]+) -> ([0-9a-f]+)\s+size (\d+)->(\d+)\s+sim=([\d.]+)\s+name=(.*)',l)
    if m:
        if cur: print(cur[0],'hunks=%d'%cur[1])
        b=int(m.group(2),16); n=whoreach.who(F,rev,b)
        k=[x for x in KEY if x in n]
        cur=['%s->%s %s->%s sim=%s %s | reach(%d): %s%s'%(m.group(1),m.group(2),m.group(3),m.group(4),m.group(5),m.group(6).strip()[:34],len(n),' '.join(k[:9]),'' if k else ' '.join(sorted(n)[:5])),0]
    elif l.startswith('  -- ') and cur: cur[1]+=1
if cur: print(cur[0],'hunks=%d'%cur[1])
